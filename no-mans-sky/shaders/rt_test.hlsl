// The ray test of src/rt_selftest.hpp: 8x8 rays along +z; (instance's number << 8 | 1) per hit, 0 per miss.
[[vk::binding(0, 0)]] RaytracingAccelerationStructure scene;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> result;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	RayDesc r;
	r.Origin = float3(id.xy * 0.25 - 0.875, 0); r.Direction = float3(0, 0, 1); r.TMin = 0; r.TMax = 100;
	RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
	q.TraceRayInline(scene, RAY_FLAG_NONE, 0xFF, r);
	q.Proceed();
	result[id.y * 8 + id.x] = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? q.CommittedInstanceID() << 8 | 1 : 0;
}
