// FC6 RTGI Phase 1: copies FC6's depth buffer (D32 plane) into an R32F texture on the graphics queue,
// so the trace can run later on the async compute queue without racing the next frame's depth writes.
// Same root signature as p1_trace.hlsl (b0, table t1 + u0).

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view;
	row_major float4x4 g_inv_proj;
	row_major float4x4 g_view_proj;
	float4 g_cam_pos;
	float4 g_size;
	uint4  g_mode;
	float4 g_params;
	uint4  g_extra;                  // x = instance probe stride, y/z = G-buffer sample grid size
};

Texture2D<float> g_src : register(t1);
RWTexture2D<float> g_dst : register(u0);

[numthreads(8, 8, 1)]
void copy_depth(uint3 id : SV_DispatchThreadID)
{
	if (id.x < (uint)g_size.x && id.y < (uint)g_size.y)
		g_dst[id.xy] = g_src.Load(int3(id.xy, 0));
}
