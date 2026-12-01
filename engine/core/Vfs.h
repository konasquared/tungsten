#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tungsten {

struct VirtualPath {
    std::string scheme;
    std::string relativePath;

    std::string String() const { return scheme + "://" + relativePath; }
};

std::optional<VirtualPath> ParseVirtualPath(std::string_view path);
std::optional<std::string> NormalizeVirtualPath(std::string_view path);
std::optional<std::string> JoinVirtualPath(std::string_view directory, std::string_view relativePath);
std::optional<std::string> VirtualPathParent(std::string_view path);
std::string VirtualPathFilename(std::string_view path);
std::string VirtualPathExtension(std::string_view path);
// Resolves legacy project-relative references as well as explicit virtual paths.
std::string ProjectAssetPath(std::string_view path);

enum class SeekOrigin { Begin, Current, End };

class IVfsReadStream {
public:
    virtual ~IVfsReadStream() = default;
    virtual size_t Read(void* dst, size_t bytes) = 0;
    // Valid cursor positions span [0, Size()]. Failed seeks leave the cursor unchanged.
    virtual bool Seek(int64_t offset, SeekOrigin origin) = 0;
    virtual uint64_t Tell() const = 0;
    virtual uint64_t Size() const = 0;
    virtual bool Eof() const = 0;
};

class IVfsWriteStream {
public:
    virtual ~IVfsWriteStream() = default;
    virtual size_t Write(const void* src, size_t bytes) = 0;
    virtual bool Seek(int64_t offset, SeekOrigin origin) = 0;
    virtual bool Flush() = 0;
    virtual uint64_t Tell() const = 0;
};

struct VfsStat {
    bool exists = false;
    bool isDirectory = false;
    uint64_t sizeBytes = 0;
    int64_t lastWriteTimeNs = 0;
    bool isReadOnly = false;
};

struct VfsDirEntry {
    std::string name;
    std::string virtualPath;
    bool isDirectory = false;
    uint64_t sizeBytes = 0;
};

class IVfsMount {
public:
    virtual ~IVfsMount() = default;
    virtual bool IsReadOnly() const = 0;
    virtual bool Exists(std::string_view relPath) const { return Stat(relPath).exists; }
    virtual VfsStat Stat(std::string_view relPath) const = 0;
    // Mount listings return mount-relative paths in virtualPath. The VFS adds the scheme and prefix.
    virtual std::vector<VfsDirEntry> ListDir(std::string_view relPath, bool recursive = false) const = 0;
    // Open streams own their backing state and remain usable after unmounting.
    virtual std::unique_ptr<IVfsReadStream> OpenRead(std::string_view relPath) const = 0;
    virtual std::optional<std::vector<uint8_t>> ReadAllBytes(std::string_view relPath) const;
    virtual std::unique_ptr<IVfsWriteStream> OpenWrite(std::string_view relPath) = 0;
    virtual bool CreateDirectories(std::string_view relPath) = 0;
    virtual bool Remove(std::string_view relPath) = 0;
    virtual std::optional<std::filesystem::path> ResolvePhysicalPath(std::string_view) const {
        return std::nullopt;
    }
};

class PhysicalMount final : public IVfsMount {
public:
    // The root is canonicalized at construction. Symlinks inside it are excluded.
    explicit PhysicalMount(std::filesystem::path root, bool readOnly = false);
    bool IsReadOnly() const override { return m_readOnly; }
    VfsStat Stat(std::string_view relPath) const override;
    std::vector<VfsDirEntry> ListDir(std::string_view relPath, bool recursive = false) const override;
    std::unique_ptr<IVfsReadStream> OpenRead(std::string_view relPath) const override;
    std::unique_ptr<IVfsWriteStream> OpenWrite(std::string_view relPath) override;
    bool CreateDirectories(std::string_view relPath) override;
    bool Remove(std::string_view relPath) override;
    std::optional<std::filesystem::path> ResolvePhysicalPath(std::string_view relPath) const override;

private:
    std::filesystem::path m_root;
    bool m_readOnly;
};

class MemoryMount final : public IVfsMount {
public:
    explicit MemoryMount(bool readOnly = false);
    // Seeds a mount with files and their parent directories, including read-only mounts.
    explicit MemoryMount(std::vector<std::pair<std::string, std::vector<uint8_t>>> files, bool readOnly = false);
    bool IsReadOnly() const override { return m_readOnly; }
    VfsStat Stat(std::string_view relPath) const override;
    std::vector<VfsDirEntry> ListDir(std::string_view relPath, bool recursive = false) const override;
    std::unique_ptr<IVfsReadStream> OpenRead(std::string_view relPath) const override;
    std::unique_ptr<IVfsWriteStream> OpenWrite(std::string_view relPath) override;
    bool CreateDirectories(std::string_view relPath) override;
    bool Remove(std::string_view relPath) override;

private:
    struct State;
    std::shared_ptr<State> m_state;
    bool m_readOnly;
};

class VirtualFileSystem {
public:
    using MountId = uint64_t;
    // Returns zero for invalid registrations. Earlier registrations win equal-priority ties.
    MountId Mount(std::string_view scheme, std::string_view mountPrefix, int priority,
                  std::shared_ptr<IVfsMount> mount);
    bool Unmount(MountId id);
    void ClearMounts();

    bool Exists(std::string_view path) const { return Stat(path).exists; }
    VfsStat Stat(std::string_view path) const;
    std::vector<VfsDirEntry> ListDir(std::string_view path, bool recursive = false) const;
    std::unique_ptr<IVfsReadStream> OpenRead(std::string_view path) const;
    std::optional<std::vector<uint8_t>> ReadAllBytes(std::string_view path) const;
    std::optional<std::string> ReadAllText(std::string_view path) const;
    std::optional<std::filesystem::path> ResolvePhysicalPath(std::string_view path) const;

    // Writes replace files. Create the parent directory first when needed.
    std::unique_ptr<IVfsWriteStream> OpenWrite(std::string_view path);
    bool WriteAllBytes(std::string_view path, std::span<const uint8_t> bytes);
    bool WriteAllText(std::string_view path, std::string_view text);
    bool CreateDirectories(std::string_view path);
    bool Remove(std::string_view path);

private:
    struct Mounted {
        MountId id;
        std::string scheme;
        std::string prefix;
        int priority;
        std::shared_ptr<IVfsMount> mount;
    };
    struct Resolved {
        std::shared_ptr<IVfsMount> mount;
        std::string relativePath;
        VfsStat stat;
    };

    std::vector<Mounted> Snapshot(std::string_view scheme) const;
    static Resolved FindEntry(const std::vector<Mounted>& mounts, std::string_view path);
    static Resolved ResolveRead(const std::vector<Mounted>& mounts, std::string_view path);
    Resolved ResolveRead(std::string_view path) const;
    Resolved ResolveWrite(std::string_view path) const;

    mutable std::shared_mutex m_mutex;
    std::vector<Mounted> m_mounts;
    MountId m_nextMountId = 1;
};

} // namespace tungsten
