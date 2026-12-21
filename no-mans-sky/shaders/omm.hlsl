// Opacity micromaps for leaves and grates: for the small triangles inside each triangle of a mesh, whether its texture keeps them (opaque), cuts them away
// (transparent), or is unsure (both within it). Worked out once per mesh and texture; rays then ask the texture only where it's unsure.
// One thread: 16 small triangles, one 32 bit word (2 bits each, in the order the specification gives, along its space filling curve).
[[vk::binding(0, 1)]] Texture2D<float4> tex[4096];
[[vk::binding(17, 0)]] SamplerState lin;
struct push { uint64_t ib, uv, dst; uint kind, stride, slot, tris; float limit; uint level, at_index, at_bits; };      // kind: 1 16 bit list, 2 float uvs, 8 no list
[[vk::push_constant]] push C;

uint idx(uint i)
{
	if (C.kind & 8) return i;
	if (!(C.kind & 1)) return vk::RawBufferLoad<uint>(C.ib + i * 4);
	uint w = vk::RawBufferLoad<uint>(C.ib + (i >> 1) * 4); return i & 1 ? w >> 16 : w & 0xFFFF;
}
float2 uv_of(uint v)
{
	uint64_t at = C.uv + (uint64_t)v * C.stride;
	if (C.kind & 2) return vk::RawBufferLoad<float2>(at);
	uint h = vk::RawBufferLoad<uint>(at); return float2(f16tof32(h & 0xFFFF), f16tof32(h >> 16));
}
// the specification's way from a place along the curve to the small triangle's corners (as weights of corners 1 and 2)
uint even_bits(uint x) { x &= 0x55555555; x = (x | (x >> 1)) & 0x33333333; x = (x | (x >> 2)) & 0x0f0f0f0f; x = (x | (x >> 4)) & 0x00ff00ff; x = (x | (x >> 8)) & 0x0000ffff; return x; }
uint prefix_eor(uint x) { x ^= (x >> 1) & 0x7fff7fff; x ^= (x >> 2) & 0x3fff3fff; x ^= (x >> 4) & 0x0fff0fff; x ^= (x >> 8) & 0x00ff00ff; return x; }
void corners(uint index, uint level, out float2 a, out float2 b, out float2 c)
{
	uint b0 = even_bits(index), b1 = even_bits(index >> 1), fx = prefix_eor(b0), fy = prefix_eor(b0 & ~b1), t = fy ^ b1;
	uint iu = (fx & ~t) | (b0 & ~t) | (~b0 & ~fx & t), iv = fy ^ b0, iw = (~fx & ~t) | (b0 & ~t) | (~b0 & fx & t), m = (1u << level) - 1;
	iu &= m; iv &= m; iw &= m;
	bool up = ((iu & 1) ^ (iv & 1) ^ (iw & 1)) != 0; if (!up) { iu += 1; iv += 1; }
	float s = 1.0 / (1u << level), d = up ? s : -s; float2 p = float2(iu, iv) * s;
	a = p; b = p + float2(d, 0); c = p + float2(0, d);
}

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint words = max((1u << (2 * C.level)) / 16, 1u), tri = id.x / words, w = id.x % words;
	if (tri >= C.tris) return;
	uint3 k = uint3(idx(tri * 3), idx(tri * 3 + 1), idx(tri * 3 + 2)); float2 t0 = uv_of(k.x), t1 = uv_of(k.y), t2 = uv_of(k.z);
	uint tw, th, mips; tex[NonUniformResourceIndex(C.slot)].GetDimensions(0, tw, th, mips); float2 size = float2(tw, th);
	uint bits = 0, n = min(16u, 1u << (2 * C.level));
	for (uint j = 0; j < n; ++j)
	{
		float2 a, b, c; corners(w * 16 + j, C.level, a, b, c);
		// the small triangle in the texture
		float2 ua = t0 * (1 - a.x - a.y) + t1 * a.x + t2 * a.y, ub = t0 * (1 - b.x - b.y) + t1 * b.x + t2 * b.y, uc = t0 * (1 - c.x - c.y) + t1 * c.x + t2 * c.y;
		float2 lo = min(ua, min(ub, uc)), hi = max(ua, max(ub, uc)); float span = max((hi.x - lo.x) * size.x, (hi.y - lo.y) * size.y);
		// close looks at 10 spots, and the average over all of it from a smaller copy of the texture
		uint on = 0, off = 0;
		const float3 at[10] = { float3(0.9, 0.05, 0.05), float3(0.05, 0.9, 0.05), float3(0.05, 0.05, 0.9), float3(0.5, 0.5, 0), float3(0, 0.5, 0.5), float3(0.5, 0, 0.5), float3(1, 1, 1) / 3, float3(0.6, 0.2, 0.2), float3(0.2, 0.6, 0.2), float3(0.2, 0.2, 0.6) };
		for (uint s = 0; s < 10; ++s) { float2 u = ua * at[s].x + ub * at[s].y + uc * at[s].z; if (tex[NonUniformResourceIndex(C.slot)].SampleLevel(lin, u, 0).a >= C.limit) ++on; else ++off; }
		float avg = tex[NonUniformResourceIndex(C.slot)].SampleLevel(lin, (ua + ub + uc) / 3, clamp(ceil(log2(max(span, 1))) + 1, 0, mips - 1)).a;
		uint state = off == 0 && avg >= max(0.97, C.limit) ? 1u : on == 0 && avg < C.limit * 0.5 ? 0u : on >= off ? 3u : 2u;      // opaque, transparent, unsure (mostly kept, mostly cut away)
		bits |= state << (2 * j);
	}
	vk::RawBufferStore<uint>(C.dst + C.at_bits + (uint64_t)id.x * 4, bits);
	if (w == 0)
	{
		vk::RawBufferStore<uint2>(C.dst + (uint64_t)tri * 8, uint2(tri * words * 4, C.level | 2u << 16));      // where its bits are; how fine, 4 states
		vk::RawBufferStore<uint>(C.dst + C.at_index + (uint64_t)tri * 4, tri);
	}
}
