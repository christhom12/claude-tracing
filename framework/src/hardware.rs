//! Which fast paths a card can take. Decided by what the card and driver report, never by the card's name.

/// What the API reported. Vulkan extension or Direct3D 12 feature in brackets.
#[derive(Clone, Copy, Debug, Default)]
pub struct Reported {
    /// Rays from any shader (VK_KHR_ray_query; raytracing tier 1.1).
    pub ray_query: bool,
    /// Ray pipelines (VK_KHR_ray_tracing_pipeline; raytracing tier 1.0).
    pub pipeline: bool,
    /// Reordering that really sorts, not just accepts the call (VK_EXT/NV_ray_tracing_invocation_reorder; shader model 6.9).
    pub reorder: bool,
    /// Leaves and fences without running a shader (VK_EXT_opacity_micromap; raytracing tier 1.2).
    pub opacity_maps: bool,
    /// Geometry in clusters, "RTX Mega Geometry" (VK_NV_cluster_acceleration_structure; NVAPI).
    pub clusters: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rays {
    None,
    Query,
    /// Pipelines pay off only when the card sorts rays; otherwise queries are at least as fast.
    ReorderedPipeline,
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Plan {
    pub rays: Rays,
    pub opacity_maps: bool,
    pub clusters: bool,
}

pub fn plan(r: &Reported) -> Plan {
    let rays = match r {
        Reported { pipeline: true, reorder: true, .. } => Rays::ReorderedPipeline,
        Reported { ray_query: true, .. } => Rays::Query,
        _ => Rays::None,
    };
    let any = rays != Rays::None;
    Plan { rays, opacity_maps: any && r.opacity_maps, clusters: any && r.clusters }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn each_card_takes_its_fastest_path() {
        let basic = Reported { ray_query: true, pipeline: true, ..Default::default() };
        let all = Reported { reorder: true, opacity_maps: true, clusters: true, ..basic };
        assert_eq!(plan(&all), Plan { rays: Rays::ReorderedPipeline, opacity_maps: true, clusters: true });
        assert_eq!(plan(&basic), Plan { rays: Rays::Query, opacity_maps: false, clusters: false });
        assert_eq!(plan(&Reported { clusters: true, ..Default::default() }), Plan { rays: Rays::None, opacity_maps: false, clusters: false });
    }
}
