// Takes a game's mesh over into the world for rays: indices of 16 or 32 bits, positions and normals in many formats.
struct Job {
    index_count: u32, wide: u32, index_shift: u32, first_index: u32,      // shift: bytes to skip in `source`
    slot: u32, vertex_count: u32, stride: u32, vertex_shift: u32,
    first_vertex: u32, lowest: u32, position: u32, position_at: u32,
    normal: u32, normal_at: u32, pad0: u32, pad1: u32,
    scale: vec4f, offset: vec4f,
}
struct Vertex { pos: vec3f, normal: u32 }   // as in trace.wgsl

@group(0) @binding(0) var<uniform> job: Job;
@group(0) @binding(1) var<storage, read> source: array<u32>;
@group(0) @binding(2) var<storage, read_write> indices: array<u32>;
@group(0) @binding(3) var<storage, read_write> vertices: array<Vertex>;
// Six for each mesh of the frame: the highest index and the lowest (as its opposite, so both start at 0); or its bounds.
@group(0) @binding(4) var<storage, read_write> results: array<atomic<u32>>;

fn index(i: u32) -> u32 {
    if (job.wide != 0u) { return source[(job.index_shift >> 2u) + i]; }
    let at = job.index_shift + i * 2u;
    return (source[at >> 2u] >> ((at & 2u) * 8u)) & 0xffffu;
}
@compute @workgroup_size(64)
fn measure(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= job.index_count) { return; }
    let v = index(id.x);
    indices[job.first_index + id.x] = v;
    atomicMax(&results[job.slot * 6u], v);
    atomicMax(&results[job.slot * 6u + 1u], ~v);
}
/// Counted from the mesh's own lowest vertex, since only the part between lowest and highest is kept.
@compute @workgroup_size(64)
fn rebase(@builtin(global_invocation_id) id: vec3u) {
    if (id.x < job.index_count) { indices[job.first_index + id.x] -= job.lowest; }
}

fn stored(kind: u32, at: u32) -> vec3f {   // the kinds are `Format` in src/gather.rs
    let a = source[at];
    switch kind {
        case 1u: { return vec3f(bitcast<f32>(a), bitcast<f32>(source[at + 1u]), bitcast<f32>(source[at + 2u])); }
        case 2u: { return vec3f(unpack2x16float(a), unpack2x16float(source[at + 1u]).x); }
        case 3u: { return vec3f(unpack2x16snorm(a), unpack2x16snorm(source[at + 1u]).x); }
        case 4u: { return vec3f(unpack2x16unorm(a), unpack2x16unorm(source[at + 1u]).x); }
        case 5u: { return unpack4x8snorm(a).xyz; }
        case 6u: { return unpack4x8unorm(a).xyz * 2.0 - 1.0; }
        case 7u: { return vec3f(f32(a & 1023u), f32((a >> 10u) & 1023u), f32((a >> 20u) & 1023u)) / 1023.0 * 2.0 - 1.0; }
        default: { return vec3f(0.0); }
    }
}
fn sortable(v: f32) -> u32 {   // as whole numbers in the same order
    let b = bitcast<u32>(v);
    return select(b | 0x80000000u, ~b, (b >> 31u) != 0u);
}
fn folded(n: vec3f) -> u32 {   // as in trace.wgsl
    let p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    let q = (1.0 - abs(p.yx)) * select(vec2f(-1.0), vec2f(1.0), p >= vec2f(0.0));
    return pack2x16snorm(select(q, p, n.z >= 0.0));
}
@compute @workgroup_size(64)
fn unpack(@builtin(global_invocation_id) id: vec3u) {
    if (id.x >= job.vertex_count) { return; }
    let at = (job.vertex_shift + id.x * job.stride) >> 2u;
    var v: Vertex;
    v.pos = stored(job.position, at + (job.position_at >> 2u)) * job.scale.xyz + job.offset.xyz;
    v.normal = 0x80008000u;   // none
    if (job.normal != 0u) {
        let n = stored(job.normal, at + (job.normal_at >> 2u)) / job.scale.xyz;
        if (dot(n, n) > 1e-6) { v.normal = folded(normalize(n)); }
    }
    vertices[job.first_vertex + id.x] = v;
    for (var i = 0u; i < 3u; i++) {
        atomicMax(&results[job.slot * 6u + i], sortable(v.pos[i]));
        atomicMax(&results[job.slot * 6u + 3u + i], sortable(-v.pos[i]));
    }
}
