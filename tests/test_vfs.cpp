#include "engine/core/Vfs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

namespace {

void TestPaths() {
    const auto parsed = ParseVirtualPath(R"(res:\\models//./props\../box.glb)");
    CHECK(parsed && parsed->scheme == "res" && parsed->relativePath == "models/box.glb");
    CHECK(parsed->String() == "res://models/box.glb");
    CHECK(NormalizeVirtualPath("user:////cache/..") == "user://");
    CHECK(!NormalizeVirtualPath("res://../secret"));
    CHECK(!NormalizeVirtualPath(R"(user://cache\..\..\secret)"));
    CHECK(!NormalizeVirtualPath("http://file"));
    CHECK(!NormalizeVirtualPath("/assets/models/box.glb"));
    CHECK(!NormalizeVirtualPath("res:/models/box.glb"));
    CHECK(!NormalizeVirtualPath("res://C:/other"));
    CHECK(!NormalizeVirtualPath(std::string_view("res://foo\0bar", 13)));
    CHECK(JoinVirtualPath("res://models/props", "../box.glb") == "res://models/box.glb");
    CHECK(!JoinVirtualPath("res://models", "../../box.glb"));
    CHECK(!JoinVirtualPath("res://models", "/box.glb"));
    CHECK(VirtualPathParent("res://box.glb") == "res://");
    CHECK(VirtualPathFilename("res://models/box.glb") == "box.glb");
    CHECK(VirtualPathExtension("res://models/box.glb") == ".glb");
    CHECK(VirtualPathExtension("res://models/.draft").empty());
    CHECK(ProjectAssetPath("models/box.glb") == "res://models/box.glb");
}

void CheckWritableMount(VirtualFileSystem& vfs, IVfsMount& mount) {
    CHECK(!vfs.OpenWrite("user://dir/file"));
    CHECK(vfs.CreateDirectories("user://dir/sub"));
    CHECK(vfs.Stat("user://dir").isDirectory);
    {
        auto stream = vfs.OpenWrite("user://dir/file");
        CHECK(stream && stream->Tell() == 0);
        CHECK(stream->Write("abcdef", 6) == 6);
        CHECK(stream->Seek(-2, SeekOrigin::End) && stream->Tell() == 4);
        CHECK(stream->Write("XY", 2) == 2);
        CHECK(stream->Flush() && stream->Tell() == 6);
    }
    CHECK(vfs.WriteAllText("user://dir/sub/empty", ""));
    CHECK(vfs.ReadAllText("user://dir/sub/empty") == "");
    CHECK(!vfs.ReadAllText("user://dir/missing"));
    CHECK(!vfs.OpenRead("user://dir"));
    const auto stat = vfs.Stat("user://dir/file");
    CHECK(stat.exists && !stat.isDirectory && stat.sizeBytes == 6 && !stat.isReadOnly);
    CHECK(stat.lastWriteTimeNs > 0);
    auto stream = vfs.OpenRead("user://dir/file");
    CHECK(stream && stream->Size() == 6 && stream->Tell() == 0 && !stream->Eof());
    char buffer[8]{};
    CHECK(stream->Read(buffer, 2) == 2 && std::string_view(buffer, 2) == "ab");
    CHECK(stream->Seek(1, SeekOrigin::Current) && stream->Tell() == 3);
    CHECK(stream->Read(buffer, sizeof(buffer)) == 3 && std::string_view(buffer, 3) == "dXY");
    CHECK(stream->Eof() && stream->Read(buffer, 1) == 0);
    CHECK(!stream->Seek(1, SeekOrigin::End) && stream->Tell() == 6);
    CHECK(!stream->Seek(std::numeric_limits<int64_t>::min(), SeekOrigin::Current));
    CHECK(stream->Seek(-2, SeekOrigin::End) && !stream->Eof() && stream->Tell() == 4);
    CHECK(stream->Seek(0, SeekOrigin::Begin) && stream->Tell() == 0);
    CHECK(vfs.ReadAllText("user://dir/file") == "abcdXY");
    const auto flat = vfs.ListDir("user://dir");
    CHECK(flat.size() == 2 && flat[0].name == "file" && flat[0].sizeBytes == 6 && flat[1].isDirectory);
    const auto recursive = vfs.ListDir("user://dir", true);
    CHECK(recursive.size() == 3 && recursive.back().virtualPath == "user://dir/sub/empty");
    CHECK(mount.ListDir("dir").size() == 2);
    CHECK(mount.ListDir("dir", true).size() == 3);
    CHECK(!vfs.Remove("user://dir"));
    CHECK(vfs.Remove("user://dir/sub/empty"));
    CHECK(vfs.Remove("user://dir/sub"));
    CHECK(!vfs.Exists("user://dir/sub"));
}

void CheckReadOnlyMount(VirtualFileSystem& vfs) {
    const auto stat = vfs.Stat("res://dir/file");
    CHECK(stat.exists && stat.isReadOnly);
    CHECK(vfs.ReadAllText("res://dir/file") == "abcdXY");
    CHECK(!vfs.OpenWrite("res://dir/file"));
    CHECK(!vfs.CreateDirectories("res://other"));
    CHECK(!vfs.Remove("res://dir/file"));
}

void TestMemory() {
    VirtualFileSystem vfs;
    auto memory = std::make_shared<MemoryMount>();
    const auto writable = vfs.Mount("user", "", 0, memory);
    CHECK(writable != 0);
    CheckWritableMount(vfs, *memory);
    const auto timestamp = vfs.Stat("user://dir/file").lastWriteTimeNs;
    auto oldStream = vfs.OpenRead("user://dir/file");
    CHECK(vfs.WriteAllText("user://dir/file", "update"));
    CHECK(vfs.Stat("user://dir/file").lastWriteTimeNs > timestamp);
    CHECK(!vfs.ResolvePhysicalPath("user://dir/file"));
    CHECK(vfs.Unmount(writable));
    CHECK(!vfs.Exists("user://dir/file"));
    char buffer[6]{};
    CHECK(oldStream->Read(buffer, sizeof(buffer)) == sizeof(buffer));
    CHECK(std::string_view(buffer, sizeof(buffer)) == "abcdXY");

    auto readOnly = std::make_shared<MemoryMount>(
        std::vector<std::pair<std::string, std::vector<uint8_t>>>{{"dir/file", {'a','b','c','d','X','Y'}}},
        true);
    vfs.Mount("res", "", 0, readOnly);
    CheckReadOnlyMount(vfs);
    CHECK(!readOnly->OpenWrite("dir/file"));
    CHECK(!readOnly->CreateDirectories("other"));
    CHECK(!readOnly->Remove("dir/file"));
}

void TestPhysical() {
    namespace fs = std::filesystem;
    char pattern[] = "/tmp/tungsten-vfs-XXXXXX";
    const char* temp = mkdtemp(pattern);
    CHECK(temp);
    const fs::path base(temp);
    const auto root = base / "root";
    const auto outside = base / "root-other";
    auto physical = std::make_shared<PhysicalMount>(root);
    VirtualFileSystem vfs;
    vfs.Mount("user", "", 0, physical);
    CheckWritableMount(vfs, *physical);
    CHECK(vfs.ResolvePhysicalPath("user://dir/file") == root / "dir/file");
    CHECK(!physical->Stat("../root-other").exists);
    CHECK(fs::create_directory(outside));
    fs::create_directory_symlink(outside, root / "escape");
    fs::create_directory_symlink(root, root / "loop");
    fs::create_symlink(outside / "uncreated", root / "dangling");
    CHECK(!vfs.ResolvePhysicalPath("user://escape"));
    CHECK(!vfs.CreateDirectories("user://escape/dir"));
    CHECK(!vfs.OpenWrite("user://escape/file"));
    CHECK(!vfs.OpenWrite("user://dangling"));
    CHECK(!vfs.Remove("user://escape"));
    CHECK(fs::is_empty(outside));
    CHECK(vfs.ListDir("user://", true).size() == 2);

    auto readOnly = std::make_shared<PhysicalMount>(root, true);
    vfs.Mount("res", "", 0, readOnly);
    CheckReadOnlyMount(vfs);
    CHECK(!readOnly->OpenWrite("dir/file"));
    CHECK(!readOnly->CreateDirectories("other"));
    CHECK(!readOnly->Remove("dir/file"));
    fs::remove_all(base);
}

void TestOverlays() {
    VirtualFileSystem vfs;
    const auto base = std::make_shared<MemoryMount>();
    const auto writable = vfs.Mount("res", "", 0, base);
    CHECK(writable != 0);
    CHECK(vfs.CreateDirectories("res://assets/blocked"));
    CHECK(vfs.WriteAllText("res://assets/blocked/child", "unreachable"));
    CHECK(vfs.WriteAllText("res://assets/shared", "base"));
    CHECK(vfs.WriteAllText("res://assets/base", "base"));
    const auto overlay = std::make_shared<MemoryMount>(
        std::vector<std::pair<std::string, std::vector<uint8_t>>>{
            {"shared", {'h','i'}}, {"only", {'o'}}, {"blocked", {'f'}}}, true);
    const auto high = vfs.Mount("res://", "assets", 10, overlay);
    CHECK(high != 0);
    vfs.Mount("res", "virtual/compiled", 20, overlay);
    CHECK(vfs.ReadAllText("res://assets/shared") == "hi");
    CHECK(vfs.Stat("res://assets/shared").isReadOnly);
    CHECK(!vfs.Exists("res://assets/blocked/child"));
    CHECK(vfs.ListDir("res://assets", true).size() == 4);
    CHECK(vfs.ListDir("res://virtual").front().virtualPath == "res://virtual/compiled");
    CHECK(vfs.Stat("res://virtual").isDirectory);
    CHECK(!vfs.Exists("res://asset/shared"));
    CHECK(vfs.WriteAllText("res://assets/shared", "new base"));
    CHECK(vfs.ReadAllText("res://assets/shared") == "hi");
    CHECK(vfs.Unmount(high) && !vfs.Unmount(high));
    CHECK(vfs.ReadAllText("res://assets/shared") == "new base");
    CHECK(vfs.Exists("res://assets/blocked/child"));
    const auto highWritable = vfs.Mount("res", "assets", 10, std::make_shared<MemoryMount>());
    CHECK(vfs.WriteAllText("res://assets/shared", "new top"));
    CHECK(vfs.ReadAllText("res://assets/shared") == "new top");
    CHECK(vfs.Remove("res://assets/shared"));
    CHECK(vfs.ReadAllText("res://assets/shared") == "new base");
    CHECK(vfs.Unmount(highWritable));
    vfs.ClearMounts();
    CHECK(!vfs.Exists("res://"));
}

void TestConcurrentMountChanges() {
    VirtualFileSystem vfs;
    const auto base = std::make_shared<MemoryMount>(
        std::vector<std::pair<std::string, std::vector<uint8_t>>>{{"file", {'a'}}}, true);
    const auto overlay = std::make_shared<MemoryMount>(
        std::vector<std::pair<std::string, std::vector<uint8_t>>>{{"file", {'b'}}}, true);
    vfs.Mount("res", "", 0, base);
    std::atomic<bool> ready = false;
    std::jthread reader([&] {
        ready = true;
        for (int i = 0; i < 500; ++i) {
            const auto data = vfs.ReadAllText("res://file");
            CHECK(data == "a" || data == "b");
        }
    });
    while (!ready) {
        std::this_thread::yield();
    }
    for (int i = 0; i < 500; ++i) {
        CHECK(vfs.Unmount(vfs.Mount("res", "", 1, overlay)));
    }
}

} // namespace

int main() {
    TestPaths();
    TestMemory();
    TestPhysical();
    TestOverlays();
    TestConcurrentMountChanges();
    std::puts("test_vfs: ALL CHECKS PASSED");
}
