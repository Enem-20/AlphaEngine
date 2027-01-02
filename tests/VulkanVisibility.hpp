#pragma once

// Included with indexed::Renderer to use the same texture, framebuffer,
// submission and timestamp paths for the direct and indirect draws.
struct VisibilityScene {
    Scene scene;
    MeshVisibility plan{{}, {1,1,0}, 2};
    static constexpr std::uint32_t sides[][3]{{0,1,2}, {0,2,3}, {1,2,3}};
    Model levels[3]{{Scene::vertices, sides[0]}, {Scene::vertices, sides[1]}, {Scene::vertices, sides[2]}};
    std::array<Asset<Model>,3> assets;

    explicit VisibilityScene(unsigned unique) : scene(Geometry::Meshes, 4096, unique) {
        for (unsigned i = 0; i < assets.size(); ++i) {
            assets[i] = MUST(Asset<Model>::take({"Model", sizeof(Model), alignof(Model), &levels[i], 65537+i}));
            plan.levels[i] = &assets[i];
        }
        // All levels have the same projected size. Only the shape changes.
        for (unsigned i = 0; i < scene.meshes.size(); ++i) {
            auto& mesh = scene.meshes[i];
            const float distance = i%4 == 0 ? 1.f : i%4 == 1 ? 2.f : i%4 == 2 ? 6.f : 18.f;
            for (auto& x : mesh.rowX) x *= distance;
            for (auto& y : mesh.rowY) y *= distance;
            mesh.rowW[3] = distance;
        }
    }

    void select(bool indirect) {
        for (unsigned i = 0; i < scene.meshes.size(); ++i) {
            scene.quads[i].gpuVisibility = indirect ? &plan : nullptr;
            unsigned level = plan.lodDistance > 0 ? i%4 : 0;
            while (level && !plan.levels[level-1]) --level;
            scene.meshes[i].model = (indirect || !level) ? &scene.model : plan.levels[level-1];
        }
    }
};

void checkVisibility(VulkanDevice& gpu, Renderer& renderer) {
    std::printf("visibility_supported=%d multi_draw=%d\n", gpu.gpuVisibility != GpuVisibility::Off, gpu.multiDrawIndirect);
    MeshVisibility plan{{}, {1,1,0}};
    {
        Scene small(Geometry::Meshes, MeshVisibility::minimumInstances-1, 1);
        for (auto& quad : small.quads) quad.gpuVisibility = &plan;
        CHECK(renderer.pixels(small, *renderer.prepare(small, false))[3] == 255);
        CHECK(!renderer.visibility().size() && !renderer.visibility().bytes());
    }
    if (gpu.gpuVisibility == GpuVisibility::Off) return;
    const bool indexed = renderer.supported();
    {
        Scene scene(Geometry::Meshes, 4096, indexed ? 16 : 1);
        for (unsigned i = 0; i < scene.meshes.size(); ++i) {
            auto& m = scene.meshes[i];
            if (i%7 == 1) m.rowX[3] += 10;
            if (i%7 == 2) m.rowY[3] -= 10;
            if (i%7 == 3) m.rowW[3] = -.1f;
        }
        // The second chunk has a partial final workgroup and visible objects.
        // This also exercises drawIndirectFirstInstance with texture indices.
        const auto tail = scene.quads[1];
        scene.quads.insert(scene.quads.begin()+97, 129, tail);
        const auto n = scene.quads.size();
        scene.visible = {n,n,n};
        auto reference = renderer.pixels(scene, *renderer.prepare(scene, indexed));
        CHECK(reference[3] && !reference[11]);
        for (auto& quad : scene.quads) quad.gpuVisibility = &plan;
        CHECK(renderer.pixels(scene, *renderer.prepare(scene, indexed)) == reference);
        CHECK(renderer.visibility().size() == 1 && renderer.visibility().bytes());
        if (gpu.multiDrawIndirect) {
            gpu.multiDrawIndirect = false;
            CHECK(renderer.pixels(scene, *renderer.prepare(scene, indexed)) == reference);
            gpu.multiDrawIndirect = true;
        }
        // Switch back to direct drawing and then a separate indirect range.
        for (unsigned i = 1024; i < 1280; ++i) scene.quads[i].gpuVisibility = nullptr;
        CHECK(renderer.pixels(scene, *renderer.prepare(scene, indexed)) == reference);
        CHECK(renderer.visibility().size() == 2);
    }
    {
        VisibilityScene test(indexed ? 8 : 1);
        auto& scene = test.scene;
        const auto compareLods = [&] {
            test.select(false);
            const auto rgba = renderer.pixels(scene, *renderer.prepare(scene, indexed));
            test.select(true);
            CHECK(renderer.pixels(scene, *renderer.prepare(scene, indexed)) == rgba);
            CHECK(renderer.visibility().size() == 1);
        };
        compareLods();
        test.plan.levels[1] = nullptr;
        compareLods();
        test.plan.levels[2] = nullptr;
        compareLods();
    }
    {
        Scene scene(Geometry::Meshes, 4096, 1);
        for (auto& quad : scene.quads) quad.gpuVisibility = &plan;
        VisibilityGrid grid{};
        plan.grid = &grid;
        grid.depth.fill(.05f / .5f);
        constexpr auto center = 4 * (size.width * (size.height/2) + size.width/2) + 3;
        auto& mesh = scene.meshes[32*64+32];
        const auto draw = [&] { return renderer.pixels(scene, *renderer.prepare(scene, false)); };
        CHECK(!draw()[center]);
        grid.depth.fill(0);
        CHECK(draw()[center] == 255);
        grid.depth.fill(.05f / .5f);
        mesh.rowW[3] = .25f; // In front of the occluder.
        CHECK(draw()[center] == 255);
        plan.grid = nullptr;
        mesh.rowW[3] = 1;
        CHECK(draw()[center] == 255);
    }
}

void benchmarkVisibility(const VulkanDevice& gpu, const VkPhysicalDeviceProperties& properties, Renderer& renderer) {
    if (gpu.gpuVisibility == GpuVisibility::Off) {
        std::puts("visibility unsupported");
        return;
    }
    VisibilityScene test(1);
    Snapshot frame(1);
    frame.groupInstances = true;
    const auto initial = test.scene.quads;
    // Alternating elongated and small objects in ascending depth order.
    // Both paths run Snapshot's normal Z sort and opaque grouping. Switching
    // between L2/L3 with depth-sorted input requires a second sort on CPU.
    test.plan.half.z = 1;
    for (bool mixed : {true, false}) {
        test.plan.lodDistance = mixed ? 2.f : 0.f;
        if (!mixed) test.plan.levels = {};
        std::vector<std::uint8_t> reference;
        for (bool indirect : {false, true}) {
            auto& scene = test.scene;
            scene.quads = initial;
            for (unsigned i = 0; i < scene.meshes.size(); ++i) {
                auto& mesh = scene.meshes[i];
                const float distance = 24 + float(i) / 512;
                for (auto& x : mesh.rowX) x *= distance / mesh.rowW[3];
                for (auto& y : mesh.rowY) y *= distance / mesh.rowW[3];
                mesh.rowW = {0, 0, i%2 ? 0.f : distance * .25f, distance};
                scene.quads[i].z = distance;
                scene.quads[i].id = i + 1;
                scene.quads[i].gpuVisibility = indirect ? &test.plan : nullptr;
                mesh.model = mixed && !indirect ? test.plan.levels[1+i%2] : &scene.model;
            }
            const auto source = scene.quads;
            const auto order = [&] {
                auto& items = frame.shards[0].quads;
                items.swap(scene.quads);
                items = source;
                frame.collect();
                scene.quads.swap(frame.sorted);
            };
            order();
            const auto pixels = renderer.pixels(scene, *renderer.prepare(scene, false));
            if (!indirect) reference = pixels;
            else CHECK(pixels == reference);
            measureFrames(gpu, properties, renderer, scene, false, order,
                [&](const TextureBatch& batch, unsigned frames) {
                    CHECK(renderer.visibility().size() == (indirect ? 1 : 0));
                    CHECK(renderer.counts(batch).first == (mixed && !indirect ? 2 : 1));
                    std::printf("visibility indirect=%d mixed_lod=%d instances=4096 input_runs=%zu scratch=%llu frames=%u",
                        indirect, mixed, renderer.counts(batch).first,
                        static_cast<unsigned long long>(renderer.visibility().bytes()), frames);
                });
        }
    }
}
