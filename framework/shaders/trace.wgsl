// The path tracer, one source for Vulkan (SPIR-V) and Direct3D 12 (HLSL, shader model 6.5).
// Rays are followed in the world: from each surface to the sun, to one lamp, and on to the next surface.
// `Settings` is TraceSettings in src/settings.rs: with 0 bounces it is direct light and occlusion, with 8 and more a path tracer.
enable wgpu_ray_query;

struct Settings {
    rays: u32, bounces: u32, flags: u32, ray_distance: f32,
    ao_distance: f32, gi_strength: f32, refl_strength: f32, refl_roughness: f32,
    firefly: f32, sun_cos: f32, lamp_candidates: u32, caustics_range: f32,
}
struct Frame {
    cfg: Settings,
    eye: vec3f, frame: u32,
    right: vec3f, width: u32,
    up: vec3f, height: u32,
    forward: vec3f, lamps: u32,
    to_sun: vec3f, centred: u32,
    sun: vec3f, water_level: f32,   // light on a surface that faces the sun
    sky: vec3f, water: u32,         // overhead; whether there is any water
    horizon: vec3f, pad3: f32,
}
struct Vertex { pos: vec3f, normal: u32 }   // the normal folded; 0x80008000: it has none
struct Object { first_index: u32, first_vertex: u32, material: u32, pad: u32 }
struct Material { albedo: vec3f, roughness: f32, glow: vec3f, metal: f32 }   // water: metal is -1, glow what a metre takes away
struct FirstHit { dist: f32, normal: u32, albedo_roughness: u32, glow: u32 }   // unpacked in denoise.wgsl
struct Lamp { pos: vec3f, radius: f32, power: vec3f, pad: f32 }

@group(0) @binding(0) var world: acceleration_structure;
@group(0) @binding(1) var<uniform> f: Frame;
@group(0) @binding(2) var<storage, read> vertices: array<Vertex>;
@group(0) @binding(3) var<storage, read> indices: array<u32>;
@group(0) @binding(4) var<storage, read> objects: array<Object>;
@group(0) @binding(5) var<storage, read> materials: array<Material>;
@group(0) @binding(6) var<storage, read> lamps: array<Lamp>;
@group(0) @binding(7) var<storage, read_write> light: array<vec4f>;
@group(0) @binding(8) var<storage, read> shine_table: array<vec2f>;
@group(0) @binding(9) var<storage, read_write> first_hits: array<FirstHit>;   // only written for the denoiser
@group(0) @binding(10) var<storage, read> caustics: array<u32>;
@group(0) @binding(11) var<storage, read_write> landed: array<atomic<u32>>;   // the same, while it is made

const PI = 3.14159265;
const SHINE_SIZE = 32u;   // SIZE in src/shine.rs
const SUN_SHADOWS = 1u;
const LAMP_SHADOWS = 2u;
const AMBIENT = 4u;
const WATER = 8u;
const CAUSTICS = 16u;
const ADDED = 32u;       // only what a game lacks: what the sun and lamps give the first surface is kept apart
// Water has a mask of its own, so that rays can pass through it or look for nothing else.
const SOLID = 1u;
const WET = 2u;
const INTO_WATER = 1.0 / 1.33;
const GRID = 512u;       // CAUSTICS_GRID in src/render.rs
const PER_CELL = 4u;
const ONE_RAY = 1024.0;

var<private> seed: u32;
var<private> first: Hit;
var<private> first_dist: f32;
var<private> plain: vec3f;   // that part, without the surface's colour
fn random() -> f32 {   // PCG
    seed = seed * 747796405u + 2891336453u;
    let w = ((seed >> ((seed >> 28u) + 4u)) ^ seed) * 277803737u;
    return f32(((w >> 22u) ^ w) >> 8u) / 16777216.0;
}

fn frame_of(n: vec3f) -> mat3x3f {
    let s = select(-1.0, 1.0, n.z >= 0.0);
    let a = -1.0 / (s + n.z);
    let b = n.x * n.y * a;
    return mat3x3f(vec3f(1.0 + s * n.x * n.x * a, s * b, -s * n.x), vec3f(b, s + n.y * n.y * a, -n.y), n);
}
fn around(axis: vec3f, cos_max: f32) -> vec3f {   // evenly within a cone
    let c = 1.0 - random() * (1.0 - cos_max);
    let a = 2.0 * PI * random();
    return frame_of(axis) * vec3f(sqrt(max(1.0 - c * c, 0.0)) * vec2f(cos(a), sin(a)), c);
}
fn over_surface(n: vec3f) -> vec3f {   // by the cosine to the normal
    let r = random();
    let a = 2.0 * PI * random();
    return frame_of(n) * vec3f(sqrt(r) * vec2f(cos(a), sin(a)), sqrt(1.0 - r));
}

fn unfold(v: u32) -> vec3f {
    let p = unpack2x16snorm(v);
    var n = vec3f(p, 1.0 - abs(p.x) - abs(p.y));
    let t = max(-n.z, 0.0);
    n.x -= select(-t, t, n.x >= 0.0);
    n.y -= select(-t, t, n.y >= 0.0);
    return normalize(n);
}
struct Hit { found: bool, pos: vec3f, normal: vec3f, flat_normal: vec3f, material: u32 }

fn blocked(from_pos: vec3f, dir: vec3f, dist: f32) -> bool {
    var q: ray_query;
    rayQueryInitialize(&q, world, RayDesc(RAY_FLAG_TERMINATE_ON_FIRST_HIT | RAY_FLAG_FORCE_OPAQUE, SOLID, 0.0, dist, from_pos, dir));
    while (rayQueryProceed(&q)) {}
    return rayQueryGetCommittedIntersection(&q).kind != RAY_QUERY_INTERSECTION_NONE;
}
fn trace(from_pos: vec3f, dir: vec3f, what: u32) -> Hit {
    var q: ray_query;
    rayQueryInitialize(&q, world, RayDesc(RAY_FLAG_FORCE_OPAQUE, what, 0.0, f.cfg.ray_distance, from_pos, dir));
    while (rayQueryProceed(&q)) {}
    let i = rayQueryGetCommittedIntersection(&q);
    var h: Hit;
    if (i.kind == RAY_QUERY_INTERSECTION_NONE) { return h; }
    let o = objects[i.instance_custom_data];
    let at = o.first_index + i.primitive_index * 3u;
    let a = vertices[o.first_vertex + indices[at]];
    let b = vertices[o.first_vertex + indices[at + 1u]];
    let c = vertices[o.first_vertex + indices[at + 2u]];
    let w = vec3f(1.0 - i.barycentrics.x - i.barycentrics.y, i.barycentrics);
    // Normals go through the inverse transpose, so stretched things are lit correctly.
    let m = i.world_to_object;
    let turn = transpose(mat3x3f(m[0], m[1], m[2]));
    h.found = true;
    h.flat_normal = normalize(turn * cross(b.pos - a.pos, c.pos - a.pos));
    h.normal = h.flat_normal;
    if (a.normal != 0x80008000u) {
        let n = turn * (unfold(a.normal) * w.x + unfold(b.normal) * w.y + unfold(c.normal) * w.z);
        if (dot(n, n) > 1e-12) { h.normal = normalize(n); }
    }
    if (dot(h.flat_normal, dir) > 0.0) { h.flat_normal = -h.flat_normal; }
    if (dot(h.normal, h.flat_normal) < 0.0) { h.normal = -h.normal; }
    h.pos = i.object_to_world * vec4f(a.pos * w.x + b.pos * w.y + c.pos * w.z, 1.0);
    h.material = o.material;
    return h;
}
// Off the surface by a little more the further it is from the origin, where numbers are coarser.
fn lifted(h: Hit) -> vec3f {
    let far = max(max(abs(h.pos.x), abs(h.pos.y)), abs(h.pos.z));
    return h.pos + h.flat_normal * max(1e-4, far * 1e-6);
}

fn is_water(m: Material) -> bool { return m.metal < 0.0 && (f.cfg.flags & WATER) != 0u; }
// How much smooth water mirrors, from either side. `ratio`: INTO_WATER, or 1.33 on the way out.
fn water_mirror(c: f32, ratio: f32) -> f32 {
    let t2 = 1.0 - ratio * ratio * (1.0 - c * c);
    if (t2 <= 0.0) { return 1.0; }
    let t = sqrt(t2);
    let a = (ratio * c - t) / (ratio * c + t);
    let b = (c - ratio * t) / (c + ratio * t);
    return 0.5 * (a * a + b * b);
}
// Where a place under water lies in the caustics: followed back along the sun's light to the water's level.
fn caustics_cell(p: vec3f) -> vec2f {
    let down = refract(-f.to_sun, vec3f(0.0, 1.0, 0.0), INTO_WATER);
    let at = p.xz + down.xz * ((f.water_level - p.y) / down.y);
    let cell = 2.0 * f.cfg.caustics_range / f32(GRID);
    return (at - floor(f.eye.xz / cell) * cell) / cell + 0.5 * f32(GRID);   // in steps of a cell, so it doesn't swim
}
fn landed_at(c: vec2i) -> f32 {
    let i = clamp(c, vec2i(0), vec2i(i32(GRID) - 1));
    return f32(caustics[u32(i.y) * GRID + u32(i.x)]) / (ONE_RAY * f32(PER_CELL));
}
// How much the waves gather or spread the sun's light here. 1: as under flat water.
fn gathered(p: vec3f) -> f32 {
    if ((f.cfg.flags & CAUSTICS) == 0u) { return 1.0; }
    let at = caustics_cell(p) - 0.5;
    let edge = 1.0 - 2.0 * max(abs(at.x / f32(GRID) - 0.5), abs(at.y / f32(GRID) - 0.5));
    if (edge <= 0.0) { return 1.0; }
    let c = vec2i(floor(at));
    let w = fract(at);
    let v = mix(mix(landed_at(c), landed_at(c + vec2i(1, 0)), w.x), mix(landed_at(c + vec2i(0, 1)), landed_at(c + vec2i(1, 1)), w.x), w.y);
    return mix(1.0, v, clamp(edge * 10.0, 0.0, 1.0));
}
// The sun under water: its direction there, and what is left of its light on a surface that faces it.
struct Sunlight { dir: vec3f, light: vec3f }
fn sun_in_water(p: vec3f, takes: vec3f) -> Sunlight {
    var s: Sunlight;
    let l = around(f.to_sun, f.cfg.sun_cos);
    if (l.y <= 0.0) { return s; }
    s.dir = -refract(-l, vec3f(0.0, 1.0, 0.0), INTO_WATER);
    let up = trace(p, s.dir, WET);
    if (!up.found) { return s; }
    let way = distance(p, up.pos);
    if ((f.cfg.flags & SUN_SHADOWS) != 0u && (blocked(p, s.dir, way) || blocked(up.pos, l, f.cfg.ray_distance))) { return s; }
    s.light = f.sun * (1.0 - water_mirror(l.y, INTO_WATER)) * l.y / s.dir.y * exp(-takes * way) * gathered(p);
    return s;
}

fn sky(dir: vec3f) -> vec3f {
    return mix(f.horizon, f.sky, sqrt(clamp(dir.y, 0.0, 1.0)));
}

struct Surface { albedo: vec3f, f0: vec3f, alpha: f32, shiny: bool }

fn surface(m: Material) -> Surface {
    var s: Surface;
    s.shiny = m.roughness <= f.cfg.refl_roughness;
    s.f0 = mix(vec3f(0.04), m.albedo, m.metal);
    s.alpha = max(m.roughness * m.roughness, 1e-3);
    // A metal that isn't given reflections would be black: it is treated as matt instead.
    s.albedo = select(m.albedo, m.albedo * (1.0 - m.metal), s.shiny);
    return s;
}
fn fresnel(f0: vec3f, c: f32) -> vec3f { return f0 + (1.0 - f0) * pow(1.0 - clamp(c, 0.0, 1.0), 5.0); }   // rounding can take a cosine past 1
// How much the shine gives back in all, by the angle of view: exact values from src/shine.rs. Rough things reflect far
// less at low angles than Fresnel alone says; without that, ground would go dark towards the horizon.
fn shine(s: Surface, nv: f32) -> vec3f {
    let at = vec2f(sqrt(clamp(nv, 0.0, 1.0)), sqrt(s.alpha)) * f32(SHINE_SIZE - 1u);
    let a = min(vec2u(at), vec2u(SHINE_SIZE - 2u));
    let w = at - vec2f(a);
    let i = a.y * SHINE_SIZE + a.x;
    let t = mix(mix(shine_table[i], shine_table[i + 1u], w.x), mix(shine_table[i + SHINE_SIZE], shine_table[i + SHINE_SIZE + 1u], w.x), w.y);
    return s.f0 * t.x + t.y;
}
fn masking(alpha: f32, c: f32) -> f32 { return 2.0 * c / (c + sqrt(alpha * alpha + (1.0 - alpha * alpha) * c * c)); }

// Light from `l` towards `v`, times the cosine.
fn reflect_light(s: Surface, n: vec3f, v: vec3f, l: vec3f) -> vec3f {
    let nl = dot(n, l);
    let nv = max(dot(n, v), 1e-4);
    if (nl <= 0.0) { return vec3f(0.0); }
    if (!s.shiny) { return s.albedo / PI * nl; }
    let h = normalize(v + l);
    let nh = max(dot(n, h), 0.0);
    let fr = fresnel(s.f0, max(dot(v, h), 0.0));
    let a2 = s.alpha * s.alpha;
    // The same as nh * nh * (a2 - 1) + 1, which rounds to 0 on mirrors.
    let off = cross(n, h);
    let d = dot(off, off) + a2 * nh * nh;
    let mirror = fr * (a2 / (PI * d * d)) * masking(s.alpha, nl) * masking(s.alpha, nv) / (4.0 * nl * nv);
    return ((1.0 - shine(s, nv)) * s.albedo / PI + mirror * f.cfg.refl_strength) * nl;
}

fn direct(h: Hit, s: Surface, v: vec3f, inside: bool, takes: vec3f) -> vec3f {
    let p = lifted(h);
    var sum = vec3f(0.0);
    if (inside) {
        let l = sun_in_water(p, takes);
        if (any(l.light > vec3f(0.0)) && dot(h.flat_normal, l.dir) > 0.0) { sum += reflect_light(s, h.normal, v, l.dir) * l.light; }
    }
    let l = around(f.to_sun, f.cfg.sun_cos);
    if (!inside && dot(h.flat_normal, l) > 0.0) {
        let c = reflect_light(s, h.normal, v, l) * f.sun;
        if (any(c > vec3f(0.0)) && ((f.cfg.flags & SUN_SHADOWS) == 0u || !blocked(p, l, f.cfg.ray_distance))) { sum += c; }
    }
    if (f.lamps > 0u) {
        // Some lamps are weighed by the light they would give here, and one is taken in proportion (resampling, Talbot 2005).
        // With few lamps that is all of them. The result is the same on average for any number, only the noise differs.
        let all = f.lamps <= f.cfg.lamp_candidates;
        let n = select(max(f.cfg.lamp_candidates, 1u), f.lamps, all);
        var total = 0.0;
        var best = vec3f(0.0);
        var best_dir = vec3f(0.0);
        var best_dist = 0.0;
        for (var i = 0u; i < n; i++) {
            let lamp = lamps[select(min(u32(random() * f32(f.lamps)), f.lamps - 1u), i, all)];
            let to = lamp.pos + lamp.radius * around(vec3f(0.0, 1.0, 0.0), -1.0) - p;
            let dist = length(to);
            let dir = to / dist;
            if (dot(h.flat_normal, dir) <= 0.0) { continue; }
            var c = reflect_light(s, h.normal, v, dir) * lamp.power / max(dist * dist, 1e-4);
            if (inside) { c *= exp(-takes * dist); }
            let weight = dot(c, vec3f(0.2126, 0.7152, 0.0722));
            if (weight <= 0.0) { continue; }
            total += weight;
            if (random() * total < weight) {
                best = c / weight;
                best_dir = dir;
                best_dist = dist;
            }
        }
        if (total > 0.0 && ((f.cfg.flags & LAMP_SHADOWS) == 0u || !blocked(p, best_dir, best_dist * 0.999))) {
            sum += best * total * f32(f.lamps) / f32(n);
        }
    }
    return sum;
}

fn held(c: vec3f, bounce: u32) -> vec3f {
    let top = max(max(c.x, c.y), c.z);
    if (bounce == 0u || f.cfg.firefly <= 0.0 || top <= f.cfg.firefly) { return c; }
    return c * (f.cfg.firefly / top);
}

fn path(from_pos: vec3f, first_dir: vec3f) -> vec3f {
    var pos = from_pos;
    var dir = first_dir;
    var carry = vec3f(1.0);
    var sum = vec3f(0.0);
    var takes = vec3f(0.0);
    var deep = vec3f(0.0);   // the colour of deep water
    var inside = false;
    var straight = true;     // only water so far: the sun itself can be seen in it
    if (f.water != 0u && (f.cfg.flags & WATER) != 0u) {
        let over = trace(from_pos, vec3f(0.0, 1.0, 0.0), WET);
        if (over.found) { inside = true; takes = materials[over.material].glow; deep = materials[over.material].albedo; }
    }
    var bounce = 0u;
    // Passing water isn't a bounce, but light can be caught under it: that ends after a while.
    for (var step = 0u; step < 2u * f.cfg.bounces + 6u; step++) {
        let h = trace(pos, dir, SOLID | WET);
        if (step == 0u) { first = h; first_dist = distance(pos, h.pos); }
        if (inside) {
            var left = vec3f(0.0);
            if (h.found) { left = exp(-takes * distance(pos, h.pos)); }
            sum += held(carry * (1.0 - left) * deep * 0.5 * (f.sky + f.horizon), bounce);
            carry *= left;
            if (!h.found) { return sum; }
        }
        if (!h.found) {
            sum += held(carry * sky(dir), bounce);
            if (step > 0u && straight && f.cfg.sun_cos < 1.0 && dot(dir, f.to_sun) >= f.cfg.sun_cos) { sum += carry * f.sun / (2.0 * PI * (1.0 - f.cfg.sun_cos)); }
            return sum;
        }
        var m = materials[h.material];
        if (is_water(m)) {
            let entering = h.flat_normal.y > 0.0;   // the side the ray came from
            var n = h.normal;
            if (dot(n, dir) > -1e-3) { n = h.flat_normal; }
            let ratio = select(1.33, INTO_WATER, entering);
            if (random() < water_mirror(-dot(n, dir), ratio)) {
                dir = reflect(dir, n);
                if (dot(dir, h.flat_normal) <= 0.0) { dir = reflect(dir, h.flat_normal); }
                pos = lifted(h);
            } else {
                dir = refract(dir, n, ratio);
                if (dot(dir, h.flat_normal) >= 0.0) { dir = reflect(dir, h.flat_normal); }
                pos = 2.0 * h.pos - lifted(h);
                inside = entering;
                takes = m.glow;
                deep = m.albedo;
            }
            continue;
        }
        if (m.metal < 0.0) { m = Material(m.albedo, 0.05, vec3f(0.0), 0.0); }   // water switched off: a dark mirror
        straight = false;
        let s = surface(m);
        var here = direct(h, s, -dir, inside, takes);
        if (bounce == 0u && (f.cfg.flags & ADDED) != 0u) {
            plain += here * carry / max(s.albedo, vec3f(0.001));
            here = vec3f(0.0);
        }
        sum += held(carry * (m.glow + here), bounce);
        pos = lifted(h);

        if (bounce == f.cfg.bounces) {
            if ((f.cfg.flags & AMBIENT) != 0u) {
                let up = over_surface(h.normal);
                if (dot(up, h.flat_normal) > 0.0 && !blocked(pos, up, f.cfg.ao_distance)) {
                    var from_sky = sky(up);
                    if (inside) { from_sky *= exp(-takes * max(f.water_level - pos.y, 0.0)); }
                    sum += held(carry * s.albedo * from_sky, bounce);
                }
            }
            break;
        }
        // On to the next surface: mirrored or scattered, by how much of each there is.
        let v = -dir;
        var mirror = 0.0;
        if (s.shiny) {
            let sh = shine(s, dot(h.normal, v));
            let a = max(max(sh.x, sh.y), sh.z);
            let b = max(max(s.albedo.x, s.albedo.y), s.albedo.z) * (1.0 - a);
            mirror = clamp(a / max(a + b, 1e-4), 0.05, 1.0);
        }
        if (random() < mirror) {
            // The normals that can be seen from v (Heitz 2018), so few rays are wasted at low angles.
            let t = frame_of(h.normal);
            let ve = normalize(vec3f(s.alpha, s.alpha, 1.0) * (v * t));
            let len2 = dot(ve.xy, ve.xy);
            let t1 = select(vec3f(1.0, 0.0, 0.0), vec3f(-ve.y, ve.x, 0.0) / sqrt(max(len2, 1e-12)), len2 > 1e-8);
            let t2 = cross(ve, t1);
            let r = sqrt(random());
            let a = 2.0 * PI * random();
            let x = r * cos(a);
            let k = 0.5 * (1.0 + ve.z);
            let y = (1.0 - k) * sqrt(max(1.0 - x * x, 0.0)) + k * r * sin(a);
            let nh = x * t1 + y * t2 + sqrt(max(1.0 - x * x - y * y, 0.0)) * ve;
            let half_dir = t * normalize(vec3f(s.alpha * nh.xy, max(nh.z, 1e-6)));
            dir = reflect(-v, half_dir);
            let nl = dot(h.normal, dir);
            if (nl <= 0.0 || dot(h.flat_normal, dir) <= 0.0) { break; }
            carry *= fresnel(s.f0, max(dot(v, half_dir), 0.0)) * masking(s.alpha, nl) / mirror * f.cfg.refl_strength;
        } else {
            dir = over_surface(h.normal);
            if (dot(h.flat_normal, dir) <= 0.0) { break; }
            var left = vec3f(1.0);
            if (s.shiny) { left = 1.0 - shine(s, dot(h.normal, v)); }
            carry *= s.albedo * left / (1.0 - mirror) * f.cfg.gi_strength;
        }
        if (bounce >= 3u) {   // paths that carry little end early, the others make up for them
            let stay = clamp(max(max(carry.x, carry.y), carry.z), 0.05, 1.0);
            if (random() >= stay) { break; }
            carry /= stay;
        }
        bounce++;
    }
    return sum;
}

/// Three numbers with one exponent, 9 bits each (as the RGB9E5 format).
fn to_rgb9e5(c: vec3f) -> u32 {
    let v = clamp(c, vec3f(0.0), vec3f(65408.0));
    let top = max(max(v.x, v.y), max(v.z, 1.0 / 65536.0));
    var e = i32(floor(log2(top))) + 16;
    if (floor(top / exp2(f32(e - 24)) + 0.5) >= 512.0) { e += 1; }
    let n = vec3u(floor(v / exp2(f32(e - 24)) + 0.5));
    return n.x | (n.y << 9u) | (n.z << 18u) | (u32(e) << 27u);
}
fn folded(n: vec3f) -> u32 {   // a direction as two numbers (octahedron)
    let p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    let q = (1.0 - abs(p.yx)) * select(vec2f(-1.0), vec2f(1.0), p >= vec2f(0.0));
    return pack2x16snorm(select(q, p, n.z >= 0.0));
}

@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= f.width || id.y >= f.height) { return; }
    let at = id.y * f.width + id.x;
    seed = (at + 1u) * 1973u + f.frame * 9277u;
    random();
    var sum = vec3f(0.0);
    for (var i = 0u; i < f.cfg.rays; i++) {
        let p = (vec2f(id.xy) + select(vec2f(random(), random()), vec2f(0.5), f.centred != 0u)) / vec2f(f32(f.width), f32(f.height)) * 2.0 - 1.0;
        sum += path(f.eye, normalize(f.forward + p.x * f.right - p.y * f.up));
    }
    var weight = 1.0;
    if ((f.cfg.flags & ADDED) != 0u) { weight = dot(plain, vec3f(0.2126, 0.7152, 0.0722)) / f32(f.cfg.rays); }
    light[at] += vec4f(sum / f32(f.cfg.rays), weight);
    if (f.centred != 0u) {
        var o: FirstHit;   // the sky: all zero, and clean as it is
        if (first.found) {
            var m = materials[first.material];
            if (m.metal < 0.0) { m = Material(vec3f(1.0), 1.0, vec3f(0.0), 0.0); }   // what is seen in water has no pattern of its own
            let s = surface(m);
            let v = -normalize(first.pos - f.eye);
            var gives = s.albedo;   // of the light that arrives, how much is seen: blurring without it keeps patterns sharp
            if (s.shiny) { let sh = shine(s, dot(first.normal, v)); gives = s.albedo * (1.0 - sh) + sh; }
            o = FirstHit(first_dist, folded(first.normal), pack4x8unorm(vec4f(sqrt(gives), select(1.0, m.roughness, s.shiny))), to_rgb9e5(m.glow));
        }
        first_hits[at] = o;
    }
}

// The sun's light through the waves: rays go down from all over a square around the camera, bend at the water, and are
// counted where they land. As many as there are cells land evenly under flat water, so the count is how much it is gathered.
@compute @workgroup_size(8, 8)
fn caustics_main(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= GRID || id.y >= GRID || f.to_sun.y <= 0.01) { return; }
    seed = (id.y * GRID + id.x + 1u) * 1973u + f.frame * 9277u;
    random();
    let cell = 2.0 * f.cfg.caustics_range / f32(GRID);
    let flat_way = 1.0 - water_mirror(f.to_sun.y, INTO_WATER);
    for (var i = 0u; i < PER_CELL; i++) {
        let part = (vec2f(f32(i % 2u), f32(i / 2u)) + vec2f(random(), random())) * 0.5;
        let xz = floor(f.eye.xz / cell) * cell + (vec2f(id.xy) + part - 0.5 * f32(GRID)) * cell;
        let l = around(f.to_sun, f.cfg.sun_cos);
        // From just over the water; whether the sun gets there is asked apart.
        let top = trace(vec3f(xz.x, f.water_level, xz.y) + l * (2.0 / l.y), -l, WET);
        if (!top.found || top.flat_normal.y <= 0.0 || !is_water(materials[top.material])) { continue; }
        if ((f.cfg.flags & SUN_SHADOWS) != 0u && blocked(top.pos, l, f.cfg.ray_distance)) { continue; }
        let c = dot(top.normal, l);
        if (c <= 0.0) { continue; }
        let down = refract(-l, top.normal, INTO_WATER);
        let ground = trace(top.pos, down, SOLID);
        if (!ground.found) { continue; }
        let at = vec2i(floor(caustics_cell(ground.pos)));
        if (any(at < vec2i(0)) || any(at >= vec2i(i32(GRID)))) { continue; }
        atomicAdd(&landed[u32(at.y) * GRID + u32(at.x)], u32(ONE_RAY * (1.0 - water_mirror(c, INTO_WATER)) / flat_way + random()));
    }
}
