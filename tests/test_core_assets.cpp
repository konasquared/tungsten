#include "engine/core/AssetHandle.h"
#include "engine/core/AssetRegistry.h"
#include "engine/core/Math.h"
#include "engine/core/Time.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

namespace {

struct DummyResource {
    int id = 0;
    std::string label;
};

void TestFixedTimestepAccumulator() {
    tungsten::FixedTimestepAccumulator acc(1.0 / 60.0, 0.25);

    // Accumulate 25ms -> 1 step (16.67ms) + ~8.33ms remainder (~0.5 alpha)
    acc.Accumulate(0.025);
    int steps = 0;
    while (acc.Step()) {
        ++steps;
    }
    CHECK(steps == 1);
    CHECK(acc.GetTotalSteps() == 1);
    CHECK(std::abs(acc.Alpha() - 0.5) < 0.02);

    // Spiral-of-death clamp: passing 5.0 seconds clamps to maxFrameDt=0.25s -> ~15 steps
    tungsten::FixedTimestepAccumulator accClamp(1.0 / 60.0, 0.25);
    accClamp.Accumulate(5.0);
    int clampedSteps = 0;
    while (accClamp.Step()) {
        ++clampedSteps;
    }
    CHECK(clampedSteps >= 14 && clampedSteps <= 15);
}

void TestMathUtilities() {
    using namespace tungsten;

    const Quat id = QuatIdentity();
    CHECK(std::abs(id.w - 1.0f) < 1e-6f);
    CHECK(Length(Forward(id) - Vec3{0.0f, 0.0f, -1.0f}) < 1e-5f);
    CHECK(Length(Right(id) - Vec3{1.0f, 0.0f, 0.0f}) < 1e-5f);
    CHECK(Length(Up(id) - Vec3{0.0f, 1.0f, 0.0f}) < 1e-5f);

    const Quat xyzw = QuatFromXYZW(0.1f, 0.2f, 0.3f, 0.9f);
    const Quat wxyz = QuatFromWXYZ(0.9f, 0.1f, 0.2f, 0.3f);
    CHECK(std::abs(xyzw.w - wxyz.w) < 1e-6f);
    CHECK(std::abs(xyzw.x - wxyz.x) < 1e-6f);

    const Quat lookRight = LookRotation(Vec3{1.0f, 0.0f, 0.0f});
    CHECK(Length(Forward(lookRight) - Vec3{1.0f, 0.0f, 0.0f}) < 1e-4f);
    CHECK(Length(Right(lookRight) - Vec3{0.0f, 0.0f, 1.0f}) < 1e-4f);

    const Quat q90 = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(90.0f));
    const Quat qHalf = Slerp(id, q90, 0.5f);
    const Vec3 fwdHalf = Forward(qHalf);
    CHECK(std::abs(fwdHalf.x + std::sin(DegToRad(45.0f))) < 1e-4f);
    CHECK(std::abs(fwdHalf.z + std::cos(DegToRad(45.0f))) < 1e-4f);

    const Mat4 m = ComposeMatrix(Vec3{3.0f, 4.0f, -5.0f}, q90, Vec3{2.0f, 2.0f, 2.0f});
    const Vec3 p = ExtractPosition(m);
    CHECK(Length(p - Vec3{3.0f, 4.0f, -5.0f}) < 1e-5f);
}

} // namespace

// Using tungsten namespace cleanly inside test bodies without polluting CHECK macro
int main() {
    {
        int unloadCount = 0;
        tungsten::AssetRegistry<DummyResource> reg(
            [&unloadCount](DummyResource&) { ++unloadCount; },
            true);
        auto h1 = reg.Emplace("crate", 42, "initial");
        CHECK(h1.IsValid());
        CHECK(h1->id == 42);
        CHECK(h1.RefCount() == 1);
        CHECK(reg.Count() == 1);

        auto h2 = reg.Load("crate", [](std::string_view) {
            return std::make_unique<DummyResource>(DummyResource{99, "ignored"});
        });
        CHECK(h2.IsValid() && h2->id == 42 && h1.RefCount() == 2);

        CHECK(reg.Reload(h1, std::make_unique<DummyResource>(DummyResource{108, "reloaded"})));
        CHECK(h1->id == 108 && h2->label == "reloaded");

        const uint32_t oldSlot = h1.SlotIndex();
        const uint32_t oldGen = h1.Generation();
        reg.Unload(h1);
        CHECK(!h1.IsValid() && !h2.IsValid() && reg.Count() == 0);
        CHECK(unloadCount == 2);

        auto h3 = reg.Emplace("crate_v2", 256, "new");
        CHECK(h3.IsValid() && h3.SlotIndex() == oldSlot && h3.Generation() != oldGen);
        CHECK(!h1.IsValid());
        h3.Reset();
        CHECK(reg.Count() == 0 && unloadCount == 3);
    }

    TestFixedTimestepAccumulator();
    TestMathUtilities();

    std::printf("test_core_assets: ALL CHECKS PASSED\n");
    return 0;
}
