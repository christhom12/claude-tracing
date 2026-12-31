// The traced light into a finished picture. A game lights with the sun, its lamps, and sky light that is the same
// everywhere. Rays know how much sky really gets to a place and what light comes back from other things. The picture is
// multiplied by the ratio of the two, so every texture and colour stays the artists' own. Where the world for rays isn't
// what the game shows (something isn't in it yet), the picture stays as it is.
struct Camera { eye: vec3f, pad0: f32, right: vec3f, pad1: f32, up: vec3f, pad2: f32, forward: vec3f, pad3: f32 }
struct Compose {
    now: Camera, traced_by: Camera,
    width: u32, height: u32, view: u32, transfer: u32,
    depth_a: f32, depth_b: f32, depth_w: f32, strength: f32,
    sky: vec3f, white: f32, horizon: vec3f, split: f32,
}
struct Hit { dist: f32, normal: u32, albedo_roughness: u32, glow: u32 }   // as in trace.wgsl

@group(0) @binding(0) var<uniform> c: Compose;
@group(0) @binding(1) var picture: texture_2d<f32>;
@group(0) @binding(2) var depth: texture_2d<f32>;
@group(0) @binding(3) var<storage, read> traced: array<vec4f>;   // a: what the sun and lamps give directly
@group(0) @binding(4) var<storage, read> clean: array<vec2u>;
@group(0) @binding(5) var<storage, read> hits: array<Hit>;
@group(0) @binding(6) var<storage, read_write> matching: array<atomic<u32>, 2>;   // pixels looked at, and those the world for rays agrees on

const ON = 0u;
const SPLIT = 1u;
const LIGHT = 2u;
const MATCH = 3u;

fn unfold(v: u32) -> vec3f {
    let p = unpack2x16snorm(v);
    var n = vec3f(p, 1.0 - abs(p.x) - abs(p.y));
    let t = max(-n.z, 0.0);
    n.x -= select(-t, t, n.x >= 0.0);
    n.y -= select(-t, t, n.y >= 0.0);
    return normalize(n);
}
/// The part of `f.sky` over `f.horizon` that reaches an open surface: the mean of sky() in trace.wgsl around its normal.
fn open_sky(up: f32) -> f32 {
    let t = array<f32, 17>(0.0, 0.0217, 0.0519, 0.0866, 0.1248, 0.166, 0.2099, 0.2563, 0.3052, 0.3563, 0.4099, 0.466, 0.5248, 0.5866, 0.6519, 0.7217, 0.8);
    let at = clamp(up * 0.5 + 0.5, 0.0, 1.0) * 16.0;
    let i = min(u32(at), 15u);
    return mix(t[i], t[i + 1u], at - f32(i));
}
struct Change { ratio: vec3f, known: bool }
fn change(at: vec2f, d: f32) -> Change {
    var out = Change(vec3f(1.0), false);
    let s = at / vec2f(f32(c.width), f32(c.height)) * 2.0 - 1.0;
    let z = c.depth_b / (d * c.depth_w - c.depth_a);
    let way = c.now.forward + s.x * c.now.right - s.y * c.now.up;
    let pos = c.now.eye + way * abs(z);
    // The same place in the traced picture, which can be smaller and a frame old.
    let to = pos - c.traced_by.eye;
    let ahead = dot(to, c.traced_by.forward);
    if (ahead <= 0.0) { return out; }
    let wide = u32(c.traced_by.pad0);
    let high = u32(c.traced_by.pad1);
    let full = vec2f(f32(wide), f32(high));
    let q = vec2f(dot(to, c.traced_by.right) / dot(c.traced_by.right, c.traced_by.right), -dot(to, c.traced_by.up) / dot(c.traced_by.up, c.traced_by.up)) / ahead;
    let t = (q * 0.5 + 0.5) * full - 0.5;
    let base = vec2i(floor(t));
    var sum = vec3f(0.0);
    var total = 0.0;
    for (var y = -1; y <= 2; y++) { for (var x = -1; x <= 2; x++) {
        let p = base + vec2i(x, y);
        if (p.x < 0 || p.y < 0 || p.x >= i32(wide) || p.y >= i32(high)) { continue; }
        let i = u32(p.y) * wide + u32(p.x);
        let h = hits[i];
        if (h.dist <= 0.0) { continue; }
        let n = unfold(h.normal);
        let r = (vec2f(p) + 0.5) / full * 2.0 - 1.0;
        let there = c.traced_by.eye + normalize(c.traced_by.forward + r.x * c.traced_by.right - r.y * c.traced_by.up) * h.dist;
        let off = abs(dot(there - pos, n)) / (0.004 * h.dist);
        if (off > 3.0 || distance(there, pos) > 0.1 * h.dist) { continue; }
        let k = 1.5 - min(abs(vec2f(p) - t), vec2f(1.5));   // a tent as wide as three traced pixels
        let w = k.x * k.y * exp(-off);
        let a = unpack4x8unorm(h.albedo_roughness);
        let albedo = max(a.xyz * a.xyz, vec3f(0.001));
        let l = vec4f(unpack2x16float(clean[i].x), unpack2x16float(clean[i].y));
        let open = mix(c.horizon, c.sky, open_sky(n.y));
        let direct = vec3f(traced[i].w);
        sum += (direct + l.xyz / albedo) / max(direct + open, vec3f(1e-5)) * w;
        total += w;
    } }
    if (total < 0.02) { return out; }
    return Change(clamp(sum / total, vec3f(0.02), vec3f(8.0)), true);
}

// What the numbers in the picture mean, and back. 1: sRGB, 2: PQ (HDR10), otherwise light itself.
fn to_light(v: vec3f) -> vec3f {
    if (c.transfer == 1u) { return select(pow((max(v, vec3f(0.0)) + 0.055) / 1.055, vec3f(2.4)), v / 12.92, v <= vec3f(0.04045)); }
    if (c.transfer == 2u) {
        let p = pow(max(v, vec3f(0.0)), vec3f(1.0 / 78.84375));
        return pow(max(p - 0.8359375, vec3f(0.0)) / (18.8515625 - 18.6875 * p), vec3f(1.0 / 0.1593017578125));
    }
    return v;
}
fn from_light(l: vec3f) -> vec3f {
    if (c.transfer == 1u) { return select(1.055 * pow(max(l, vec3f(0.0)), vec3f(1.0 / 2.4)) - 0.055, l * 12.92, l <= vec3f(0.0031308)); }
    if (c.transfer == 2u) {
        let p = pow(max(l, vec3f(0.0)), vec3f(0.1593017578125));
        return pow((0.8359375 + 18.8515625 * p) / (1.0 + 18.6875 * p), vec3f(78.84375));
    }
    return l;
}

@vertex
fn whole(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    return vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0);
}
@fragment
fn compose(@builtin(position) at: vec4f) -> @location(0) vec4f {
    let p = vec2i(at.xy);
    let before = textureLoad(picture, p, 0);
    let there = vec2u(at.xy / vec2f(f32(c.width), f32(c.height)) * vec2f(textureDimensions(depth)));   // the game may render smaller
    let d = textureLoad(depth, vec2i(there), 0).x;
    let z = c.depth_b / (d * c.depth_w - c.depth_a);
    let sky = !(abs(z) < 5e4);
    var k = Change(vec3f(1.0), false);
    if (!sky) {
        k = change(at.xy, d);
        if ((p.x & 7) == 0 && (p.y & 7) == 0) {
            atomicAdd(&matching[0], 1u);
            if (k.known) { atomicAdd(&matching[1], 1u); }
        }
    }
    let white = c.white;
    if (c.view == LIGHT) { return vec4f(from_light(select(k.ratio * 0.5, vec3f(0.5), sky) * white), before.w); }
    if (c.view == MATCH && !sky) {
        let l = to_light(before.xyz) * 0.5;
        return vec4f(from_light(l + select(vec3f(0.5, 0.0, 0.0), vec3f(0.0, 0.25, 0.0), k.known) * white), before.w);
    }
    if (c.view == SPLIT && at.x < c.split * f32(c.width)) { return before; }
    if (!k.known) { return before; }
    return vec4f(from_light(to_light(before.xyz) * mix(vec3f(1.0), k.ratio, c.strength)), before.w);
}
