// The framework's own denoiser, for every card and without any maker's files: light is gathered over frames, then blurred
// along surfaces, less where it is already calm (after SVGF, Schied 2017). A second, short memory finds light that has
// changed, so a flash or a lamp put out doesn't linger (after RELAX's fast history).
struct Camera { eye: vec3f, pad0: f32, right: vec3f, pad1: f32, up: vec3f, pad2: f32, forward: vec3f, pad3: f32 }
struct Filter { now: Camera, before: Camera, width: u32, height: u32, step: u32, frames: f32, first: u32, pad0: u32, pad1: u32, pad2: u32 }
// Kept small, since there are two of each for every pixel: 16, 16 and 8 bytes. The structures below are what they hold.
struct PackedHit { dist: f32, normal: u32, albedo_roughness: u32, glow: u32 }   // as in trace.wgsl
struct PackedHistory { light: vec2u, quick: u32, moments: u32 }
struct FirstHit { normal: vec3f, dist: f32, albedo: vec3f, roughness: f32, glow: vec3f }
struct History { light: vec3f, count: f32, quick: vec3f, square: f32, mean: f32 }
struct Pixel { light: vec3f, variance: f32 }

@group(0) @binding(0) var<uniform> f: Filter;
@group(0) @binding(1) var<storage, read> traced: array<vec4f>;
@group(0) @binding(2) var<storage, read> hits: array<PackedHit>;
@group(0) @binding(3) var<storage, read> old_hits: array<PackedHit>;
@group(0) @binding(4) var<storage, read> old_history: array<PackedHistory>;
@group(0) @binding(5) var<storage, read_write> history: array<PackedHistory>;
@group(0) @binding(6) var<storage, read> source: array<vec2u>;
@group(0) @binding(7) var<storage, read_write> result: array<vec2u>;

fn half4(v: vec4f) -> vec2u {
    let c = min(v, vec4f(60000.0));
    return vec2u(pack2x16float(c.xy), pack2x16float(c.zw));
}
fn full4(v: vec2u) -> vec4f { return vec4f(unpack2x16float(v.x), unpack2x16float(v.y)); }
/// Three numbers with one exponent, 9 bits each (as the RGB9E5 format).
fn to_rgb9e5(c: vec3f) -> u32 {
    let v = clamp(c, vec3f(0.0), vec3f(65408.0));
    let top = max(max(v.x, v.y), max(v.z, 1.0 / 65536.0));
    var e = i32(floor(log2(top))) + 16;
    if (floor(top / exp2(f32(e - 24)) + 0.5) >= 512.0) { e += 1; }
    let n = vec3u(floor(v / exp2(f32(e - 24)) + 0.5));
    return n.x | (n.y << 9u) | (n.z << 18u) | (u32(e) << 27u);
}
fn from_rgb9e5(v: u32) -> vec3f {
    return vec3f(f32(v & 511u), f32((v >> 9u) & 511u), f32((v >> 18u) & 511u)) * exp2(f32(v >> 27u) - 24.0);
}
fn unfold(v: u32) -> vec3f {   // a direction from two numbers (octahedron)
    let p = unpack2x16snorm(v);
    var n = vec3f(p, 1.0 - abs(p.x) - abs(p.y));
    let t = max(-n.z, 0.0);
    n.x -= select(-t, t, n.x >= 0.0);
    n.y -= select(-t, t, n.y >= 0.0);
    return normalize(n);
}
fn hit(h: PackedHit) -> FirstHit {
    let a = unpack4x8unorm(h.albedo_roughness);
    return FirstHit(unfold(h.normal), h.dist, max(a.xyz * a.xyz, vec3f(0.001)), a.w, from_rgb9e5(h.glow));
}
fn memory(h: PackedHistory) -> History {
    let l = full4(h.light);
    let m = unpack2x16float(h.moments);
    return History(l.xyz, l.w, from_rgb9e5(h.quick), m.x, m.y);
}
fn remembered(h: History) -> PackedHistory {
    return PackedHistory(half4(vec4f(h.light, h.count)), to_rgb9e5(h.quick), pack2x16float(min(vec2f(h.square, h.mean), vec2f(60000.0))));
}
fn pixel(v: vec2u) -> Pixel { let c = full4(v); return Pixel(c.xyz, c.w); }
fn packed(p: Pixel) -> vec2u { return half4(vec4f(p.light, p.variance)); }

fn brightness(c: vec3f) -> f32 { return dot(c, vec3f(0.2126, 0.7152, 0.0722)); }
fn ray(c: Camera, p: vec2f) -> vec3f {
    let s = (p + 0.5) / vec2f(f32(f.width), f32(f.height)) * 2.0 - 1.0;
    return normalize(c.forward + s.x * c.right - s.y * c.up);
}
fn inside(p: vec2i) -> bool { return p.x >= 0 && p.y >= 0 && p.x < i32(f.width) && p.y < i32(f.height); }
fn index(p: vec2i) -> u32 { return u32(p.y) * f.width + u32(p.x); }
/// The light that arrives, without the surface's own colour and glow.
fn arriving(i: u32) -> vec3f {
    let h = hit(hits[i]);
    return max(traced[i].xyz - h.glow, vec3f(0.0)) / h.albedo;
}

@compute @workgroup_size(8, 8)
fn over_time(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= f.width || id.y >= f.height) { return; }
    let p = vec2i(id.xy);
    let at = index(p);
    let h = hit(hits[at]);
    var out: History;
    if (h.dist <= 0.0) {
        history[at] = remembered(out);
        result[at] = packed(Pixel(traced[at].xyz, 0.0));
        return;
    }
    let light = arriving(at);
    let pos = f.now.eye + ray(f.now, vec2f(p)) * h.dist;

    // Where it was in the frame before, from the four pixels around that which show the same surface.
    var old: History;
    var sum = 0.0;
    let to = pos - f.before.eye;
    let z = dot(to, f.before.forward);
    if (f.first == 0u && z > 0.0) {
        let q = vec2f(dot(to, f.before.right) / dot(f.before.right, f.before.right), -dot(to, f.before.up) / dot(f.before.up, f.before.up)) / z;
        let s = (q * 0.5 + 0.5) * vec2f(f32(f.width), f32(f.height)) - 0.5;
        let base = vec2i(floor(s));
        let w = fract(s);
        for (var i = 0; i < 4; i++) {
            let o = vec2i(i & 1, i >> 1u);
            let c = base + o;
            if (!inside(c)) { continue; }
            let k = index(c);
            let g = hit(old_hits[k]);
            if (g.dist <= 0.0 || dot(g.normal, h.normal) < 0.9 || abs(g.roughness - h.roughness) > 0.1) { continue; }
            let there = f.before.eye + ray(f.before, vec2f(c)) * g.dist;
            if (abs(dot(there - pos, h.normal)) > 0.01 * h.dist) { continue; }
            let part = max(mix(1.0 - w.x, w.x, f32(o.x)) * mix(1.0 - w.y, w.y, f32(o.y)), 1e-3);
            let v = memory(old_history[k]);
            old.light += v.light * part; old.quick += v.quick * part; old.count += v.count * part; old.square += v.square * part; old.mean += v.mean * part;
            sum += part;
        }
    }
    let b = brightness(light);
    if (sum > 0.01) {
        old.light /= sum; old.quick /= sum; old.count /= sum; old.square /= sum; old.mean /= sum;
        // Mirrors show something else at every step of the camera, so they remember less while it moves.
        let moved = distance(f.now.eye, f.before.eye) / h.dist + distance(normalize(f.now.forward), normalize(f.before.forward));
        let most = f.frames / (1.0 + 400.0 * moved * (1.0 - h.roughness) * (1.0 - h.roughness));
        out.count = min(old.count + 1.0, max(most, 1.0));
        out.light = mix(old.light, light, 1.0 / out.count);
        out.quick = mix(old.quick, light, 1.0 / min(out.count, 3.0));
        out.square = mix(old.square, b * b, 1.0 / min(out.count, 16.0));
        out.mean = mix(old.mean, b, 1.0 / min(out.count, 16.0));
    } else {
        out = History(light, 1.0, light, b * b, b);
    }
    history[at] = remembered(out);
    // How unsure the light is. With few frames of its own a pixel asks its neighbours.
    var variance = max(out.square - out.mean * out.mean, 0.0);
    if (out.count < 4.0) {
        var m = vec2f(0.0);
        var n = 0.0;
        for (var y = -2; y <= 2; y++) { for (var x = -2; x <= 2; x++) {
            let c = p + vec2i(x, y);
            if (!inside(c) || hits[index(c)].dist <= 0.0 || dot(unfold(hits[index(c)].normal), h.normal) < 0.9) { continue; }
            let v = brightness(arriving(index(c)));
            m += vec2f(v, v * v);
            n += 1.0;
        } }
        variance = max(variance, max(m.y / n - m.x * m.x / (n * n), 0.0)) * 2.0;
    }
    result[at] = packed(Pixel(out.light, variance / out.count));
}

@compute @workgroup_size(8, 8)
fn blur(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= f.width || id.y >= f.height) { return; }
    let p = vec2i(id.xy);
    let at = index(p);
    let h = hit(hits[at]);
    var me = pixel(source[at]);
    if (h.dist <= 0.0) { result[at] = source[at]; return; }

    if (f.step == 1u) {
        // Has the light changed? The short memory of the neighbourhood says what it can be now; the long one is held to that.
        var m1 = vec3f(0.0);
        var m2 = vec3f(0.0);
        var n = 0.0;
        for (var y = -2; y <= 2; y++) { for (var x = -2; x <= 2; x++) {
            let c = p + vec2i(x, y);
            if (!inside(c) || hits[index(c)].dist <= 0.0 || dot(unfold(hits[index(c)].normal), h.normal) < 0.9) { continue; }
            let q = from_rgb9e5(history[index(c)].quick);
            m1 += q; m2 += q * q; n += 1.0;
        } }
        m1 /= n;
        let spread = sqrt(max(m2 / n - m1 * m1, vec3f(0.0))) * 2.0;
        let held = clamp(me.light, m1 - spread, m1 + spread);
        let off = abs(brightness(held) - brightness(me.light));
        if (off > 0.0) {
            // What is wrong once is wrong next frame too, so the long memory starts again from here.
            let count = full4(history[at].light).w;
            let fewer = mix(count, min(count, 3.0), clamp(off / max(brightness(me.light), 1e-4) * 4.0, 0.0, 1.0));
            history[at].light = half4(vec4f(held, fewer));
            me.light = held;
        }
    }

    let centre = brightness(me.light);
    let pos = f.now.eye + ray(f.now, vec2f(p)) * h.dist;
    let limit = 4.0 * sqrt(max(me.variance, 0.0)) + 1e-4;
    var sum = me.light;
    var variance = me.variance;
    var total = 1.0;
    // Sharp reflections stay sharp: the smoother the surface, the shorter the reach.
    let reach = smoothstep(0.0, 1.0, h.roughness * 3.0 / f32(f.step) + max(h.roughness - 0.5, 0.0) * 2.0);
    for (var y = -2; y <= 2; y++) { for (var x = -2; x <= 2; x++) {
        if (x == 0 && y == 0) { continue; }
        let c = p + vec2i(x, y) * i32(f.step);
        if (!inside(c)) { continue; }
        let k = index(c);
        let g = hit(hits[k]);
        if (g.dist <= 0.0) { continue; }
        let there = f.now.eye + ray(f.now, vec2f(c)) * g.dist;
        let plane = abs(dot(there - pos, h.normal)) / (0.005 * h.dist);
        let other = pixel(source[k]);
        let kernel = array<f32, 3>(1.0, 0.6667, 0.1667);
        let w = kernel[abs(x)] * kernel[abs(y)] * reach
            * pow(max(dot(g.normal, h.normal), 0.0), 64.0) * exp(-plane - abs(brightness(other.light) - centre) / limit)
            * exp(-abs(g.roughness - h.roughness) * 10.0);
        sum += other.light * w;
        variance += other.variance * w * w;
        total += w;
    } }
    var out = Pixel(sum / total, variance / (total * total));
    if (f.step == 16u) { out.light = out.light * h.albedo + h.glow; }
    result[at] = packed(out);
}
