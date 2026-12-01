#include "engine/core/Vfs.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace tungsten {
namespace {

bool IsScheme(std::string_view scheme) {
    return scheme == "res" || scheme == "user";
}

std::optional<std::string> NormalizeRelative(std::string_view path) {
    if (path.find(':') != path.npos || path.find('\0') != path.npos) {
        return std::nullopt;
    }
    std::string result;
    while (!path.empty()) {
        const auto end = path.find_first_of("/\\");
        const auto part = path.substr(0, end);
        path.remove_prefix(end == path.npos ? path.size() : end + 1);
        if (part == "..") {
            if (result.empty()) {
                return std::nullopt;
            }
            const auto slash = result.rfind('/');
            result.resize(slash == result.npos ? 0 : slash);
        } else if (!part.empty() && part != ".") {
            if (!result.empty()) {
                result += '/';
            }
            result += part;
        }
    }
    return result;
}

std::string_view Parent(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == path.npos ? std::string_view{} : path.substr(0, slash);
}

std::string_view Filename(std::string_view path) {
    return path.substr(path.rfind('/') + 1);
}

std::string AppendPath(std::string_view parent, std::string_view child) {
    if (parent.empty() || child.empty()) {
        return std::string(parent.empty() ? child : parent);
    }
    return std::string(parent) + '/' + std::string(child);
}

bool ContainsPath(std::string_view parent, std::string_view path) {
    return parent.empty() || path == parent ||
           (path.starts_with(parent) && path[parent.size()] == '/');
}

std::string_view RelativeTo(std::string_view parent, std::string_view path) {
    return parent.empty() ? path : path.substr(std::min(parent.size() + 1, path.size()));
}

std::optional<uint64_t> SeekPosition(uint64_t cursor, uint64_t size, int64_t offset, SeekOrigin origin) {
    uint64_t base = 0;
    switch (origin) {
    case SeekOrigin::Begin: break;
    case SeekOrigin::Current: base = cursor; break;
    case SeekOrigin::End: base = size; break;
    }
    if (offset < 0) {
        const auto distance = static_cast<uint64_t>(-(offset + 1)) + 1;
        if (distance > base) {
            return std::nullopt;
        }
        return base - distance;
    }
    if (static_cast<uint64_t>(offset) > size - base) {
        return std::nullopt;
    }
    return base + static_cast<uint64_t>(offset);
}

class FileDescriptor {
public:
    explicit FileDescriptor(int fd = -1) : m_fd(fd) {}
    ~FileDescriptor() {
        if (m_fd >= 0) close(m_fd);
    }
    FileDescriptor(FileDescriptor&& other) noexcept : m_fd(other.Release()) {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        std::swap(m_fd, other.m_fd);
        return *this;
    }
    int Get() const { return m_fd; }
    int Release() { return std::exchange(m_fd, -1); }
    explicit operator bool() const { return m_fd >= 0; }

private:
    int m_fd;
};

constexpr int kDirectoryFlags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY;

// Walk using directory descriptors so replacing a component with a symlink between
// validation and I/O cannot redirect an operation outside the mount.
FileDescriptor OpenDirectory(const std::filesystem::path& absolute, bool create = false) {
    if (!absolute.is_absolute()) {
        return FileDescriptor();
    }
    FileDescriptor directory(open("/", kDirectoryFlags));
    for (const auto& component : absolute.relative_path()) {
        if (!directory) {
            break;
        }
        if (component.empty()) {
            continue;
        }
        FileDescriptor child(openat(directory.Get(), component.c_str(), kDirectoryFlags));
        if (!child && create && errno == ENOENT) {
            if (mkdirat(directory.Get(), component.c_str(), 0777) < 0 && errno != EEXIST) {
                return FileDescriptor();
            }
            child = FileDescriptor(openat(directory.Get(), component.c_str(), kDirectoryFlags));
        }
        directory = std::move(child);
    }
    return directory;
}

VfsStat PhysicalStat(const struct stat& status, bool readOnly) {
    const bool directory = S_ISDIR(status.st_mode);
    if (!directory && !S_ISREG(status.st_mode)) {
        return {};
    }
    const auto size = directory ? 0 : static_cast<uint64_t>(status.st_size);
    const int64_t time = status.st_mtim.tv_sec * int64_t{1'000'000'000} + status.st_mtim.tv_nsec;
    return {true, directory, size, time, readOnly};
}

using FileHandle = std::unique_ptr<std::FILE, decltype(&std::fclose)>;

FileHandle OpenFile(const std::filesystem::path& path, bool write, uint64_t& size) {
    const auto directory = OpenDirectory(path.parent_path());
    if (!directory) {
        return {nullptr, &std::fclose};
    }
    const int mode = write ? O_WRONLY | O_CREAT : O_RDONLY;
    // Nonblocking open lets us reject special files without waiting on a FIFO.
    FileDescriptor file(openat(directory.Get(), path.filename().c_str(),
                               mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0666));
    struct stat status{};
    if (!file || fstat(file.Get(), &status) != 0 || !S_ISREG(status.st_mode) ||
        (write && ftruncate(file.Get(), 0) != 0)) {
        return {nullptr, &std::fclose};
    }
    size = write ? 0 : static_cast<uint64_t>(status.st_size);
    FileHandle stream(fdopen(file.Get(), write ? "wb" : "rb"), &std::fclose);
    if (stream) {
        file.Release();
    }
    return stream;
}

class PhysicalReadStream final : public IVfsReadStream {
public:
    PhysicalReadStream(FileHandle file, uint64_t size) : m_file(std::move(file)), m_size(size) {}

    size_t Read(void* dst, size_t bytes) override {
        const auto count = static_cast<size_t>(std::min<uint64_t>(bytes, m_size - m_cursor));
        if (count == 0) {
            return 0;
        }
        const size_t read = std::fread(dst, 1, count, m_file.get());
        m_cursor += read;
        return read;
    }
    bool Seek(int64_t offset, SeekOrigin origin) override {
        const auto pos = SeekPosition(m_cursor, m_size, offset, origin);
        if (!pos || fseeko(m_file.get(), static_cast<off_t>(*pos), SEEK_SET) != 0) {
            return false;
        }
        std::clearerr(m_file.get());
        m_cursor = *pos;
        return true;
    }
    uint64_t Tell() const override { return m_cursor; }
    uint64_t Size() const override { return m_size; }
    bool Eof() const override { return m_cursor == m_size || std::feof(m_file.get()); }

private:
    FileHandle m_file;
    uint64_t m_size;
    uint64_t m_cursor = 0;
};

class PhysicalWriteStream final : public IVfsWriteStream {
public:
    explicit PhysicalWriteStream(FileHandle file) : m_file(std::move(file)) {}

    size_t Write(const void* src, size_t bytes) override {
        if (bytes == 0) {
            return 0;
        }
        const size_t written = std::fwrite(src, 1, bytes, m_file.get());
        m_cursor += written;
        m_size = std::max(m_size, m_cursor);
        return written;
    }
    bool Seek(int64_t offset, SeekOrigin origin) override {
        const auto pos = SeekPosition(m_cursor, m_size, offset, origin);
        if (!pos || fseeko(m_file.get(), static_cast<off_t>(*pos), SEEK_SET) != 0) {
            return false;
        }
        m_cursor = *pos;
        return true;
    }
    bool Flush() override { return std::fflush(m_file.get()) == 0 && !std::ferror(m_file.get()); }
    uint64_t Tell() const override { return m_cursor; }

private:
    FileHandle m_file;
    uint64_t m_size = 0;
    uint64_t m_cursor = 0;
};

using FileBytes = std::vector<uint8_t>;

class MemoryReadStream final : public IVfsReadStream {
public:
    explicit MemoryReadStream(std::shared_ptr<const FileBytes> bytes) : m_bytes(std::move(bytes)) {}
    size_t Read(void* dst, size_t bytes) override {
        const auto count = static_cast<size_t>(std::min<uint64_t>(bytes, Size() - m_cursor));
        if (count != 0) {
            std::memcpy(dst, m_bytes->data() + m_cursor, count);
            m_cursor += count;
        }
        return count;
    }
    bool Seek(int64_t offset, SeekOrigin origin) override {
        const auto pos = SeekPosition(m_cursor, Size(), offset, origin);
        if (!pos) {
            return false;
        }
        m_cursor = *pos;
        return true;
    }
    uint64_t Tell() const override { return m_cursor; }
    uint64_t Size() const override { return m_bytes->size(); }
    bool Eof() const override { return m_cursor == Size(); }

private:
    std::shared_ptr<const FileBytes> m_bytes;
    uint64_t m_cursor = 0;
};

class MemoryWriteStream final : public IVfsWriteStream {
public:
    explicit MemoryWriteStream(std::function<bool(const FileBytes&)> commit) : m_commit(std::move(commit)) {}
    ~MemoryWriteStream() override {
        // Match buffered file streams for callers that close without flushing explicitly.
        try {
            Flush();
        } catch (...) {
        }
    }
    size_t Write(const void* src, size_t bytes) override {
        if (bytes == 0 || bytes > m_bytes.max_size() - m_cursor) {
            return 0;
        }
        m_bytes.resize(std::max(m_bytes.size(), m_cursor + bytes));
        std::memcpy(m_bytes.data() + m_cursor, src, bytes);
        m_cursor += bytes;
        m_dirty = true;
        return bytes;
    }
    bool Seek(int64_t offset, SeekOrigin origin) override {
        const auto pos = SeekPosition(m_cursor, m_bytes.size(), offset, origin);
        if (!pos) {
            return false;
        }
        m_cursor = static_cast<size_t>(*pos);
        return true;
    }
    bool Flush() override {
        if (m_dirty && !m_commit(m_bytes)) {
            return false;
        }
        m_dirty = false;
        return true;
    }
    uint64_t Tell() const override { return m_cursor; }

private:
    std::function<bool(const FileBytes&)> m_commit;
    FileBytes m_bytes;
    size_t m_cursor = 0;
    bool m_dirty = true;
};

} // namespace

std::optional<VirtualPath> ParseVirtualPath(std::string_view path) {
    const auto sep = path.find(':');
    if (sep == path.npos || !IsScheme(path.substr(0, sep)) || path.size() - sep < 3 ||
        std::string_view("/\\").find(path[sep + 1]) == path.npos ||
        std::string_view("/\\").find(path[sep + 2]) == path.npos) {
        return std::nullopt;
    }
    auto relative = NormalizeRelative(path.substr(sep + 3));
    if (!relative) {
        return std::nullopt;
    }
    return VirtualPath{std::string(path.substr(0, sep)), std::move(*relative)};
}

std::optional<std::string> NormalizeVirtualPath(std::string_view path) {
    if (const auto parsed = ParseVirtualPath(path)) {
        return parsed->String();
    }
    return std::nullopt;
}

std::optional<std::string> JoinVirtualPath(std::string_view directory, std::string_view relativePath) {
    const auto base = ParseVirtualPath(directory);
    if (!base || relativePath.starts_with('/') || relativePath.starts_with('\\')) {
        return std::nullopt;
    }
    return NormalizeVirtualPath(base->scheme + "://" + AppendPath(base->relativePath, relativePath));
}

std::optional<std::string> VirtualPathParent(std::string_view path) {
    if (const auto parsed = ParseVirtualPath(path)) {
        return parsed->scheme + "://" + std::string(Parent(parsed->relativePath));
    }
    return std::nullopt;
}

std::string VirtualPathFilename(std::string_view path) {
    const auto parsed = ParseVirtualPath(path);
    return parsed ? std::string(Filename(parsed->relativePath)) : std::string{};
}

std::string VirtualPathExtension(std::string_view path) {
    const std::string name = VirtualPathFilename(path);
    const auto dot = name.rfind('.');
    return dot == name.npos || dot == 0 ? std::string{} : name.substr(dot);
}

std::string ProjectAssetPath(std::string_view path) {
    if (path.empty()) {
        return {};
    }
    if (auto normalized = NormalizeVirtualPath(path)) {
        return std::move(*normalized);
    }
    return JoinVirtualPath("res://", path).value_or("");
}

std::optional<FileBytes> IVfsMount::ReadAllBytes(std::string_view relPath) const {
    auto stream = OpenRead(relPath);
    FileBytes bytes;
    if (!stream || stream->Size() > bytes.max_size()) {
        return std::nullopt;
    }
    bytes.resize(static_cast<size_t>(stream->Size()));
    for (size_t offset = 0; offset < bytes.size();) {
        const size_t count = stream->Read(bytes.data() + offset, bytes.size() - offset);
        if (count == 0) {
            return std::nullopt;
        }
        offset += count;
    }
    return bytes;
}

PhysicalMount::PhysicalMount(std::filesystem::path root, bool readOnly) : m_readOnly(readOnly) {
    std::error_code ec;
    if (!root.empty()) {
        const auto absolute = std::filesystem::absolute(root, ec);
        if (!ec) {
            m_root = std::filesystem::weakly_canonical(absolute, ec);
        }
        if (ec) {
            m_root.clear();
        }
    }
}

std::optional<std::filesystem::path> PhysicalMount::ResolvePhysicalPath(std::string_view relPath) const {
    const auto relative = NormalizeRelative(relPath);
    if (m_root.empty() || !relative) {
        return std::nullopt;
    }
    const auto candidate = relative->empty() ? m_root : m_root / *relative;
    std::error_code ec;
    const auto resolved = std::filesystem::weakly_canonical(candidate, ec);
    if (ec || std::ranges::mismatch(m_root, resolved).in1 != m_root.end()) {
        return std::nullopt;
    }

    // Reject links beneath the mount root, including dangling links and directory cycles.
    auto componentPath = m_root;
    for (const auto& component : std::filesystem::path(*relative)) {
        componentPath /= component;
        const auto status = std::filesystem::symlink_status(componentPath, ec);
        if (status.type() == std::filesystem::file_type::not_found) {
            break;
        }
        if (ec || std::filesystem::is_symlink(status)) {
            return std::nullopt;
        }
    }
    return candidate;
}

VfsStat PhysicalMount::Stat(std::string_view relPath) const {
    const auto path = NormalizeRelative(relPath);
    if (!path || m_root.empty()) {
        return {};
    }
    struct stat status{};
    if (path->empty()) {
        const auto directory = OpenDirectory(m_root);
        if (!directory || fstat(directory.Get(), &status) != 0) {
            return {};
        }
    } else {
        const auto candidate = m_root / *path;
        const auto parent = OpenDirectory(candidate.parent_path());
        if (!parent || fstatat(parent.Get(), candidate.filename().c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0) {
            return {};
        }
    }
    return PhysicalStat(status, m_readOnly);
}

std::vector<VfsDirEntry> PhysicalMount::ListDir(std::string_view relPath, bool recursive) const {
    std::vector<VfsDirEntry> entries;
    const auto relative = NormalizeRelative(relPath);
    if (!relative || m_root.empty()) {
        return entries;
    }

    auto list = [&](auto&& self, FileDescriptor directory, const std::string& path) -> void {
        if (!directory) {
            return;
        }
        std::unique_ptr<DIR, decltype(&closedir)> listing(fdopendir(directory.Get()), &closedir);
        if (!listing) {
            return;
        }
        const int fd = directory.Release();
        while (const auto* entry = readdir(listing.get())) {
            const std::string_view name(entry->d_name);
            if (name == "." || name == ".." || NormalizeRelative(name) != name) {
                continue;
            }
            struct stat status{};
            if (fstatat(fd, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
                continue;
            }
            const auto stat = PhysicalStat(status, m_readOnly);
            if (stat.exists) {
                const auto child = AppendPath(path, name);
                entries.push_back({std::string(name), child, stat.isDirectory, stat.sizeBytes});
                if (recursive && stat.isDirectory) {
                    self(self, FileDescriptor(openat(fd, entry->d_name, kDirectoryFlags)), child);
                }
            }
        }
    };
    list(list, OpenDirectory(relative->empty() ? m_root : m_root / *relative), *relative);
    std::ranges::sort(entries, {}, &VfsDirEntry::virtualPath);
    return entries;
}

std::unique_ptr<IVfsReadStream> PhysicalMount::OpenRead(std::string_view relPath) const {
    const auto path = NormalizeRelative(relPath);
    if (!path || path->empty() || m_root.empty()) {
        return {};
    }
    uint64_t size = 0;
    auto file = OpenFile(m_root / *path, false, size);
    return file ? std::make_unique<PhysicalReadStream>(std::move(file), size) : nullptr;
}

std::unique_ptr<IVfsWriteStream> PhysicalMount::OpenWrite(std::string_view relPath) {
    const auto path = NormalizeRelative(relPath);
    if (m_readOnly || !path || path->empty() || m_root.empty()) {
        return {};
    }
    uint64_t size = 0;
    auto file = OpenFile(m_root / *path, true, size);
    return file ? std::make_unique<PhysicalWriteStream>(std::move(file)) : nullptr;
}

bool PhysicalMount::CreateDirectories(std::string_view relPath) {
    const auto path = NormalizeRelative(relPath);
    return !m_readOnly && path && !m_root.empty() &&
           static_cast<bool>(OpenDirectory(path->empty() ? m_root : m_root / *path, true));
}

bool PhysicalMount::Remove(std::string_view relPath) {
    const auto path = NormalizeRelative(relPath);
    if (m_readOnly || !path || path->empty() || m_root.empty()) {
        return false;
    }
    const auto candidate = m_root / *path;
    const auto parent = OpenDirectory(candidate.parent_path());
    const auto name = candidate.filename();
    struct stat status{};
    if (!parent || fstatat(parent.Get(), name.c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0) {
        return false;
    }
    if (S_ISDIR(status.st_mode)) {
        return unlinkat(parent.Get(), name.c_str(), AT_REMOVEDIR) == 0;
    }
    return S_ISREG(status.st_mode) && unlinkat(parent.Get(), name.c_str(), 0) == 0;
}

struct MemoryMount::State {
    struct Node {
        std::shared_ptr<const FileBytes> bytes;
        int64_t time;
    };
    mutable std::shared_mutex mutex;
    std::map<std::string, Node, std::less<>> nodes;
    int64_t lastTime = 0;

    int64_t NextTime() {
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        lastTime = std::max(lastTime + 1, static_cast<int64_t>(now));
        return lastTime;
    }

    bool CanWrite(std::string_view path) const {
        const auto parent = nodes.find(Parent(path));
        const auto existing = nodes.find(path);
        return parent != nodes.end() && !parent->second.bytes &&
               (existing == nodes.end() || existing->second.bytes);
    }
};

MemoryMount::MemoryMount(bool readOnly) : m_state(std::make_shared<State>()), m_readOnly(readOnly) {
    m_state->nodes.emplace("", State::Node{nullptr, m_state->NextTime()});
}

MemoryMount::MemoryMount(std::vector<std::pair<std::string, FileBytes>> files, bool readOnly)
    : MemoryMount(false) {
    for (auto& [path, bytes] : files) {
        const auto relative = NormalizeRelative(path);
        if (relative && !relative->empty() && CreateDirectories(Parent(*relative)) && m_state->CanWrite(*relative)) {
            m_state->nodes.insert_or_assign(*relative,
                State::Node{std::make_shared<const FileBytes>(std::move(bytes)), m_state->NextTime()});
        }
    }
    m_readOnly = readOnly;
}

VfsStat MemoryMount::Stat(std::string_view relPath) const {
    const auto path = NormalizeRelative(relPath);
    if (!path) {
        return {};
    }
    const std::shared_lock lock(m_state->mutex);
    const auto it = m_state->nodes.find(*path);
    if (it == m_state->nodes.end()) {
        return {};
    }
    const auto& [bytes, time] = it->second;
    return {true, !bytes, bytes ? bytes->size() : 0, time, m_readOnly};
}

std::vector<VfsDirEntry> MemoryMount::ListDir(std::string_view relPath, bool recursive) const {
    std::vector<VfsDirEntry> entries;
    const auto path = NormalizeRelative(relPath);
    if (!path) {
        return entries;
    }
    const std::shared_lock lock(m_state->mutex);
    const auto prefix = path->empty() ? std::string{} : *path + '/';
    for (auto it = m_state->nodes.lower_bound(prefix);
         it != m_state->nodes.end() && it->first.starts_with(prefix); ++it) {
        const auto& [child, node] = *it;
        if (!child.empty() && (recursive || Parent(child) == *path)) {
            entries.push_back({std::string(Filename(child)), child, !node.bytes, node.bytes ? node.bytes->size() : 0});
        }
    }
    return entries;
}

std::unique_ptr<IVfsReadStream> MemoryMount::OpenRead(std::string_view relPath) const {
    const auto path = NormalizeRelative(relPath);
    if (!path) {
        return {};
    }
    const std::shared_lock lock(m_state->mutex);
    const auto it = m_state->nodes.find(*path);
    if (it == m_state->nodes.end() || !it->second.bytes) {
        return {};
    }
    return std::make_unique<MemoryReadStream>(it->second.bytes);
}

std::unique_ptr<IVfsWriteStream> MemoryMount::OpenWrite(std::string_view relPath) {
    auto path = NormalizeRelative(relPath);
    if (m_readOnly || !path || path->empty()) {
        return {};
    }
    const std::shared_lock lock(m_state->mutex);
    if (!m_state->CanWrite(*path)) {
        return {};
    }
    return std::make_unique<MemoryWriteStream>([state = m_state, path = std::move(*path)](const FileBytes& bytes) {
        const std::unique_lock lock(state->mutex);
        if (!state->CanWrite(path)) {
            return false;
        }
        state->nodes.insert_or_assign(path,
            State::Node{std::make_shared<const FileBytes>(bytes), state->NextTime()});
        return true;
    });
}

bool MemoryMount::CreateDirectories(std::string_view relPath) {
    const auto path = NormalizeRelative(relPath);
    if (m_readOnly || !path) {
        return false;
    }
    const std::unique_lock lock(m_state->mutex);
    for (size_t end = 0; end < path->size();) {
        end = path->find('/', end + 1);
        const auto part = path->substr(0, end);
        auto it = m_state->nodes.find(part);
        if (it == m_state->nodes.end()) {
            m_state->nodes.emplace(part, State::Node{nullptr, m_state->NextTime()});
        } else if (it->second.bytes) {
            return false;
        }
        if (end == path->npos) {
            break;
        }
    }
    return true;
}

bool MemoryMount::Remove(std::string_view relPath) {
    const auto path = NormalizeRelative(relPath);
    if (m_readOnly || !path || path->empty()) {
        return false;
    }
    const std::unique_lock lock(m_state->mutex);
    const auto prefix = *path + '/';
    const auto child = m_state->nodes.lower_bound(prefix);
    if (child != m_state->nodes.end() && child->first.starts_with(prefix)) {
        return false;
    }
    return m_state->nodes.erase(*path) != 0;
}

VirtualFileSystem::MountId VirtualFileSystem::Mount(
    std::string_view scheme, std::string_view mountPrefix, int priority, std::shared_ptr<IVfsMount> mount) {
    scheme = scheme.ends_with("://") ? scheme.substr(0, scheme.size() - 3) : scheme;
    const auto prefix = NormalizeRelative(mountPrefix);
    if (!IsScheme(scheme) || !prefix || !mount) {
        return 0;
    }
    const std::unique_lock lock(m_mutex);
    const auto id = m_nextMountId++;
    const auto pos = std::ranges::find_if(m_mounts, [priority](const Mounted& entry) {
        return entry.priority < priority;
    });
    m_mounts.insert(pos, Mounted{id, std::string(scheme), *prefix, priority, std::move(mount)});
    return id;
}

bool VirtualFileSystem::Unmount(MountId id) {
    const std::unique_lock lock(m_mutex);
    return std::erase_if(m_mounts, [id](const Mounted& entry) { return entry.id == id; }) != 0;
}

void VirtualFileSystem::ClearMounts() {
    const std::unique_lock lock(m_mutex);
    m_mounts.clear();
}

std::vector<VirtualFileSystem::Mounted> VirtualFileSystem::Snapshot(std::string_view scheme) const {
    const std::shared_lock lock(m_mutex);
    std::vector<Mounted> matches;
    std::ranges::copy_if(m_mounts, std::back_inserter(matches), [scheme](const Mounted& entry) {
        return entry.scheme == scheme;
    });
    return matches;
}

VirtualFileSystem::Resolved VirtualFileSystem::FindEntry(
    const std::vector<Mounted>& mounts, std::string_view path) {
    for (const auto& entry : mounts) {
        if (ContainsPath(entry.prefix, path)) {
            const auto relative = RelativeTo(entry.prefix, path);
            const auto stat = entry.mount->Stat(relative);
            if (stat.exists) {
                return {entry.mount, std::string(relative), stat};
            }
            if (relative.empty()) {
                return {nullptr, {}, {true, true, 0, 0, entry.mount->IsReadOnly()}};
            }
        } else if (ContainsPath(path, entry.prefix)) {
            return {nullptr, {}, {true, true, 0, 0, entry.mount->IsReadOnly()}};
        }
    }
    return {};
}

VirtualFileSystem::Resolved VirtualFileSystem::ResolveRead(
    const std::vector<Mounted>& mounts, std::string_view path) {
    for (auto slash = path.find('/'); slash != path.npos; slash = path.find('/', slash + 1)) {
        const auto ancestor = FindEntry(mounts, path.substr(0, slash)).stat;
        if (ancestor.exists && !ancestor.isDirectory) {
            return {};
        }
    }
    return FindEntry(mounts, path);
}

VirtualFileSystem::Resolved VirtualFileSystem::ResolveRead(std::string_view path) const {
    if (const auto parsed = ParseVirtualPath(path)) {
        return ResolveRead(Snapshot(parsed->scheme), parsed->relativePath);
    }
    return {};
}

VirtualFileSystem::Resolved VirtualFileSystem::ResolveWrite(std::string_view path) const {
    if (const auto parsed = ParseVirtualPath(path)) {
        for (const auto& entry : Snapshot(parsed->scheme)) {
            if (ContainsPath(entry.prefix, parsed->relativePath) && !entry.mount->IsReadOnly()) {
                return {entry.mount, std::string(RelativeTo(entry.prefix, parsed->relativePath)), {}};
            }
        }
    }
    return {};
}

VfsStat VirtualFileSystem::Stat(std::string_view path) const {
    return ResolveRead(path).stat;
}

std::vector<VfsDirEntry> VirtualFileSystem::ListDir(std::string_view path, bool recursive) const {
    std::vector<VfsDirEntry> entries;
    const auto parsed = ParseVirtualPath(path);
    if (!parsed) {
        return entries;
    }
    const auto mounts = Snapshot(parsed->scheme);
    if (!ResolveRead(mounts, parsed->relativePath).stat.isDirectory) {
        return entries;
    }

    auto list = [&](auto&& self, const std::string& directory) -> void {
        std::map<std::string, VfsDirEntry> children;
        for (const auto& entry : mounts) {
            if (ContainsPath(entry.prefix, directory)) {
                const auto relative = RelativeTo(entry.prefix, directory);
                for (auto child : entry.mount->ListDir(relative)) {
                    auto name = child.name;
                    child.virtualPath = AppendPath(directory, name);
                    children.try_emplace(std::move(name), std::move(child));
                }
            } else if (ContainsPath(directory, entry.prefix)) {
                const auto suffix = RelativeTo(directory, entry.prefix);
                const std::string name(suffix.substr(0, suffix.find('/')));
                children.try_emplace(name, VfsDirEntry{name, AppendPath(directory, name), true, 0});
            }
        }
        for (auto& [name, child] : children) {
            const auto relative = child.virtualPath;
            const bool isDirectory = child.isDirectory;
            child.virtualPath = parsed->scheme + "://" + relative;
            entries.push_back(std::move(child));
            if (recursive && isDirectory) {
                self(self, relative);
            }
        }
    };
    list(list, parsed->relativePath);
    return entries;
}

std::unique_ptr<IVfsReadStream> VirtualFileSystem::OpenRead(std::string_view path) const {
    const auto entry = ResolveRead(path);
    return entry.mount && !entry.stat.isDirectory ? entry.mount->OpenRead(entry.relativePath) : nullptr;
}

std::optional<FileBytes> VirtualFileSystem::ReadAllBytes(std::string_view path) const {
    const auto entry = ResolveRead(path);
    return entry.mount && !entry.stat.isDirectory ? entry.mount->ReadAllBytes(entry.relativePath) : std::nullopt;
}

std::optional<std::string> VirtualFileSystem::ReadAllText(std::string_view path) const {
    if (const auto bytes = ReadAllBytes(path)) {
        return std::string(bytes->begin(), bytes->end());
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> VirtualFileSystem::ResolvePhysicalPath(std::string_view path) const {
    const auto entry = ResolveRead(path);
    return entry.mount ? entry.mount->ResolvePhysicalPath(entry.relativePath) : std::nullopt;
}

std::unique_ptr<IVfsWriteStream> VirtualFileSystem::OpenWrite(std::string_view path) {
    const auto entry = ResolveWrite(path);
    return entry.mount ? entry.mount->OpenWrite(entry.relativePath) : nullptr;
}

bool VirtualFileSystem::WriteAllBytes(std::string_view path, std::span<const uint8_t> bytes) {
    auto stream = OpenWrite(path);
    if (!stream) {
        return false;
    }
    while (!bytes.empty()) {
        const auto count = stream->Write(bytes.data(), bytes.size());
        if (count == 0) {
            return false;
        }
        bytes = bytes.subspan(count);
    }
    return stream->Flush();
}

bool VirtualFileSystem::WriteAllText(std::string_view path, std::string_view text) {
    return WriteAllBytes(path, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

bool VirtualFileSystem::CreateDirectories(std::string_view path) {
    const auto entry = ResolveWrite(path);
    return entry.mount && entry.mount->CreateDirectories(entry.relativePath);
}

bool VirtualFileSystem::Remove(std::string_view path) {
    const auto entry = ResolveWrite(path);
    return entry.mount && entry.mount->Remove(entry.relativePath);
}

} // namespace tungsten
