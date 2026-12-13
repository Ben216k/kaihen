/*
 * Copyright (c) ouncebrew
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

// Plugin folder handling against a fake SD card: moving loose plugins into
// their folders, listing them, and which files the loader opens.
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "../../common/plugin_folder.hpp"

namespace {

constexpr Result PathNotFound = MAKERESULT(2, 1);
constexpr Result PathAlreadyExists = MAKERESULT(2, 2);
constexpr Result TargetLocked = MAKERESULT(2, 7);

struct Node {
    std::string name; ///< As it was created.
    bool directory;
    std::string data;
    std::vector<std::string> children; ///< Keys, in creation order.
};

/// A case-insensitive SD card, as FAT and exFAT are.
std::map<std::string, Node> nodes;
/// Every path stat'ed, opened or read, except the plugin root.
std::vector<std::string> touched;
/// Renames from these paths fail, like a file that is still open.
std::vector<std::string> locked;
u32 commits = 0;

std::string key(const std::string& path) {
    std::string out = path;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

std::string parentOf(const std::string& path) {
    const size_t slash = path.rfind('/');
    return slash ? path.substr(0, slash) : "/";
}

std::string leafOf(const std::string& path) {
    return path.substr(path.rfind('/') + 1);
}

void touch(const char* path) {
    if (key(path) != "/kaihen/plugins") touched.push_back(path);
}

Result add(const std::string& path, bool directory, const std::string& data = "") {
    if (nodes.count(key(path))) return PathAlreadyExists;
    auto parent = nodes.find(key(parentOf(path)));
    if (parent == nodes.end() || !parent->second.directory) return PathNotFound;
    parent->second.children.push_back(key(path));
    nodes[key(path)] = {leafOf(path), directory, data, {}};
    return 0;
}

void erase(const std::string& path) {
    auto& siblings = nodes[key(parentOf(path))].children;
    for (auto it = siblings.begin(); it != siblings.end(); ++it) {
        if (*it == key(path)) {
            siblings.erase(it);
            break;
        }
    }
    nodes.erase(key(path));
}

void reset() {
    nodes.clear();
    touched.clear();
    locked.clear();
    commits = 0;
    nodes["/"] = {"", true, "", {}};
    add("/kaihen", true);
    add("/kaihen/plugins", true);
}

/// A complete NSO: its header, with empty segments.
std::string nso() {
    std::string header(ounce::NsoHeaderSize, '\0');
    header.replace(0, 4, "NSO0");
    return header;
}

void file(const std::string& path, const std::string& data = nso()) {
    assert(R_SUCCEEDED(add(path, false, data)));
}

void folder(const std::string& path) {
    assert(R_SUCCEEDED(add(path, true)));
}

bool exists(const std::string& path, bool directory = false) {
    auto node = nodes.find(key(path));
    return node != nodes.end() && node->second.directory == directory;
}

std::string data(const std::string& path) {
    return nodes.at(key(path)).data;
}

struct OpenDirectory {
    std::vector<std::string> entries;
    size_t next;
};
std::vector<OpenDirectory> directories;
std::vector<std::string> files;

bool anyTouched(const char* part) {
    for (const std::string& path : touched)
        if (path.find(part) != std::string::npos) return true;
    return false;
}

} // namespace

extern "C" {

Result fsFsGetEntryType(FsFileSystem*, const char* path, FsDirEntryType* out) {
    touch(path);
    auto node = nodes.find(key(path));
    if (node == nodes.end()) return PathNotFound;
    *out = node->second.directory ? FsDirEntryType_Dir : FsDirEntryType_File;
    return 0;
}

Result fsFsCreateDirectory(FsFileSystem*, const char* path) {
    touch(path);
    return add(path, true);
}

Result fsFsDeleteFile(FsFileSystem*, const char* path) {
    touch(path);
    if (!exists(path)) return PathNotFound;
    erase(path);
    return 0;
}

Result fsFsRenameFile(FsFileSystem*, const char* from, const char* to) {
    touch(from);
    touch(to);
    for (const std::string& path : locked)
        if (key(path) == key(from)) return TargetLocked;
    if (!exists(from)) return PathNotFound;
    if (nodes.count(key(to))) return PathAlreadyExists;
    const std::string bytes = data(from);
    const Result rc = add(to, false, bytes);
    if (R_FAILED(rc)) return rc;
    erase(from);
    return 0;
}

Result fsFsCommit(FsFileSystem*) {
    commits++;
    return 0;
}

Result fsFsOpenDirectory(FsFileSystem*, const char* path, u32 mode, FsDir* out) {
    touch(path);
    auto node = nodes.find(key(path));
    if (node == nodes.end() || !node->second.directory) return PathNotFound;
    OpenDirectory directory = {{}, 0};
    for (const std::string& child : node->second.children) {
        const bool is_directory = nodes[child].directory;
        if ((is_directory && (mode & FsDirOpenMode_ReadDirs)) ||
            (!is_directory && (mode & FsDirOpenMode_ReadFiles)))
            directory.entries.push_back(child);
    }
    directories.push_back(directory);
    out->s.session = Handle(directories.size());
    return 0;
}

Result fsDirRead(FsDir* d, s64* total, size_t max, FsDirectoryEntry* buf) {
    assert(max == 1);
    OpenDirectory& directory = directories.at(d->s.session - 1);
    *total = 0;
    while (directory.next < directory.entries.size()) {
        // An entry removed since the folder was opened is not listed.
        auto node = nodes.find(directory.entries[directory.next++]);
        if (node == nodes.end()) continue;
        memset(buf, 0, sizeof(*buf));
        strncpy(buf->name, node->second.name.c_str(), sizeof(buf->name) - 1);
        buf->type = node->second.directory ? FsDirEntryType_Dir : FsDirEntryType_File;
        *total = 1;
        break;
    }
    return 0;
}

void fsDirClose(FsDir*) {}

Result fsFsOpenFile(FsFileSystem*, const char* path, u32, FsFile* out) {
    touch(path);
    if (!exists(path)) return PathNotFound;
    files.push_back(key(path));
    out->s.session = Handle(files.size());
    return 0;
}

Result fsFileGetSize(FsFile* f, s64* out) {
    *out = s64(nodes.at(files.at(f->s.session - 1)).data.size());
    return 0;
}

Result fsFileRead(FsFile* f, s64 off, void* buf, u64 size, u32, u64* read) {
    const std::string& bytes = nodes.at(files.at(f->s.session - 1)).data;
    const u64 left = u64(off) < bytes.size() ? bytes.size() - u64(off) : 0;
    *read = size < left ? size : left;
    memcpy(buf, bytes.data() + off, *read);
    return 0;
}

void fsFileClose(FsFile*) {}

// IPC used by openPluginSdCard. Never called by these tests.
void* armGetTls(void) {
    abort();
}

Result svcSendSyncRequest(Handle) {
    abort();
}

} // extern "C"

namespace {

FsFileSystem sd = {};

struct Listed {
    std::vector<ounce::PluginFolder> folders;
    Result rc;
};

Listed list(u32 capacity = 32) {
    std::vector<ounce::PluginFolder> folders(capacity ? capacity : 1);
    u32 count = 0;
    const Result rc = ounce::listPluginFolders(&sd, folders.data(), capacity, &count);
    folders.resize(count);
    return {folders, rc};
}

std::vector<std::string> failures;

void recordFailure(void*, const char* name, Result) {
    failures.push_back(name);
}

void move() {
    failures.clear();
    ounce::movePluginsIntoFolders(&sd, recordFailure, nullptr);
}

void testMigration() {
    reset();
    file("/kaihen/plugins/sys-tune.nso", nso() + "new tune");
    file("/kaihen/plugins/ovll.nso");
    folder("/kaihen/plugins/sys-clk");
    file("/kaihen/plugins/sys-clk/sys-clk.nso", nso() + "old clk");
    file("/kaihen/plugins/sys-clk.nso", nso() + "new clk");
    file("/kaihen/plugins/readme.txt", "text");
    move();
    assert(failures.empty());
    // Into a new folder, and over the copy in an existing folder.
    assert(exists("/kaihen/plugins/sys-tune", true));
    assert(data("/kaihen/plugins/sys-tune/sys-tune.nso") == nso() + "new tune");
    assert(!exists("/kaihen/plugins/sys-tune.nso"));
    assert(exists("/kaihen/plugins/ovll/ovll.nso"));
    assert(data("/kaihen/plugins/sys-clk/sys-clk.nso") == nso() + "new clk");
    assert(!exists("/kaihen/plugins/sys-clk.nso"));
    // Other files are left alone.
    assert(exists("/kaihen/plugins/readme.txt"));
    assert(commits >= 3);

    // Moving again changes nothing.
    const u32 before = commits;
    move();
    assert(failures.empty() && commits == before);
}

void testMigrationEdges() {
    reset();
    // Hidden files, macOS metadata and the old LayeredFS are never touched.
    file("/kaihen/plugins/._sys-clk.nso", "apple double");
    file("/kaihen/plugins/.hidden.nso");
    file("/kaihen/plugins/layeredfs.nso");
    file("/kaihen/plugins/LayeredFS.NSO.bak");
    // A file with the folder's name blocks the move.
    file("/kaihen/plugins/blocked");
    file("/kaihen/plugins/blocked.nso");
    // An uppercase extension, and a name whose case differs from its folder.
    file("/kaihen/plugins/CAPS.NSO", "caps");
    folder("/kaihen/plugins/Mixed");
    file("/kaihen/plugins/mixed.nso", "mixed");
    // A folder containing a directory named like the .nso.
    folder("/kaihen/plugins/odd");
    folder("/kaihen/plugins/odd/odd.nso");
    file("/kaihen/plugins/odd.nso");
    // A file that cannot be moved, such as one still open.
    file("/kaihen/plugins/busy.nso");
    locked.push_back("/kaihen/plugins/busy.nso");
    // A directory with the .nso extension is not a plugin file.
    folder("/kaihen/plugins/weird.nso");
    move();

    assert(exists("/kaihen/plugins/._sys-clk.nso") && exists("/kaihen/plugins/.hidden.nso"));
    assert(exists("/kaihen/plugins/layeredfs.nso") && !exists("/kaihen/plugins/layeredfs", true));
    assert(!anyTouched("._") && !anyTouched(".hidden") && !anyTouched("layeredfs"));

    assert(exists("/kaihen/plugins/blocked") && exists("/kaihen/plugins/blocked.nso"));
    assert(data("/kaihen/plugins/CAPS/CAPS.nso") == "caps");
    assert(data("/kaihen/plugins/Mixed/mixed.nso") == "mixed");
    assert(exists("/kaihen/plugins/odd.nso") && exists("/kaihen/plugins/odd/odd.nso", true));
    assert(exists("/kaihen/plugins/busy.nso") && !exists("/kaihen/plugins/busy/busy.nso"));
    assert(exists("/kaihen/plugins/weird.nso", true));

    std::vector<std::string> expected = {"blocked", "odd", "busy"};
    assert(failures == expected);
}

void testManyMigrations() {
    // More names than fit in one round.
    reset();
    std::string long_name(200, 'x');
    for (int index = 0; index < 20; index++)
        file("/kaihen/plugins/" + long_name + std::to_string(index) + ".nso");
    move();
    assert(failures.empty());
    for (int index = 0; index < 20; index++) {
        const std::string name = long_name + std::to_string(index);
        assert(exists("/kaihen/plugins/" + name + "/" + name + ".nso"));
        assert(!exists("/kaihen/plugins/" + name + ".nso"));
    }
}

void testSingleMove() {
    reset();
    file("/kaihen/plugins/one.nso", "fresh");
    folder("/kaihen/plugins/one");
    file("/kaihen/plugins/one/one.nso", "stale");
    file("/kaihen/plugins/one/one.nsp", "package");
    assert(R_SUCCEEDED(ounce::movePluginIntoFolder(&sd, "one")));
    assert(data("/kaihen/plugins/one/one.nso") == "fresh");
    assert(exists("/kaihen/plugins/one/one.nsp"));
    // Nothing to move.
    assert(R_SUCCEEDED(ounce::movePluginIntoFolder(&sd, "one")));
    assert(R_SUCCEEDED(ounce::movePluginIntoFolder(&sd, "missing")));
    assert(!exists("/kaihen/plugins/missing", true));
    assert(R_FAILED(ounce::movePluginIntoFolder(&sd, "")));
    // A name too long for a path.
    assert(R_FAILED(ounce::movePluginIntoFolder(&sd, std::string(400, 'n').c_str())));
}

void testListing() {
    reset();
    folder("/kaihen/plugins/sys-clk");
    file("/kaihen/plugins/sys-clk/sys-clk.nso");
    file("/kaihen/plugins/sys-clk/sys-clk.nsp");
    file("/kaihen/plugins/sys-clk/toolbox.json", "{\"load_priority\": 60}");
    file("/kaihen/plugins/sys-clk/._sys-clk.nso");
    folder("/kaihen/plugins/ftpsrv");
    file("/kaihen/plugins/ftpsrv/ftpsrv.nso");
    file("/kaihen/plugins/ftpsrv/toolbox.json",
         "{\"auto_start\": true, \"requires_reboot\": false, \"load_priority\": 50}");
    folder("/kaihen/plugins/ovll");
    file("/kaihen/plugins/ovll/ovll.nso");
    folder("/kaihen/plugins/early");
    file("/kaihen/plugins/early/early.nso");
    file("/kaihen/plugins/early/toolbox.json", "{\"load_priority\": 1}");
    folder("/kaihen/plugins/off");
    file("/kaihen/plugins/off/off.nso");
    file("/kaihen/plugins/off/toolbox.json", "{\"auto_start\": false, \"load_priority\": 0}");
    folder("/kaihen/plugins/broken");
    file("/kaihen/plugins/broken/broken.nso");
    file("/kaihen/plugins/broken/toolbox.json", "{\"auto_start\": false,");
    folder("/kaihen/plugins/huge");
    file("/kaihen/plugins/huge/huge.nso");
    file("/kaihen/plugins/huge/toolbox.json",
         "{\"auto_start\": false, \"pad\": \"" + std::string(ounce::MaxToolboxSize, ' ') + "\"}");
    folder("/kaihen/plugins/empty");
    file("/kaihen/plugins/empty/other.nso");
    folder("/kaihen/plugins/named-differently");
    file("/kaihen/plugins/named-differently/toolbox.json", "{}");
    folder("/kaihen/plugins/dir-nso");
    folder("/kaihen/plugins/dir-nso/dir-nso.nso");
    // Files that are not complete NSOs: a half-copied file, another format,
    // and a header whose segments run past the end of the file.
    folder("/kaihen/plugins/short");
    file("/kaihen/plugins/short/short.nso", "NSO0");
    folder("/kaihen/plugins/zip");
    file("/kaihen/plugins/zip/zip.nso", "PK\x03\x04" + std::string(0x200, 'z'));
    folder("/kaihen/plugins/cut");
    std::string cut = nso();
    const u32 offset = 0x100, size = 0x1000;
    cut.replace(0x10, 4, reinterpret_cast<const char*>(&offset), 4);
    cut.replace(0x60, 4, reinterpret_cast<const char*>(&size), 4);
    file("/kaihen/plugins/cut/cut.nso", cut + std::string(0x800, 'c'));
    file("/kaihen/plugins/cut/toolbox.json", "{\"load_priority\": 0}");
    folder("/kaihen/plugins/" + std::string(70, 'L'));
    folder("/kaihen/plugins/.offload");
    file("/kaihen/plugins/.offload/hidden.nso");
    folder("/kaihen/plugins/__MACOSX");
    folder("/kaihen/plugins/layeredfs");
    file("/kaihen/plugins/layeredfs/layeredfs.nso");
    file("/kaihen/plugins/loose.txt");

    const Listed listed = list();
    assert(R_SUCCEEDED(listed.rc));
    const char* const order[] = {
        "early", "broken", "ftpsrv", "huge", "ovll", "sys-clk",
    };
    size_t index = 0;
    for (const char* name : order) {
        assert(!strcmp(listed.folders[index].name, name));
        assert(listed.folders[index].state == ounce::PluginFolderState_Start);
        index++;
    }
    assert(listed.folders[0].load_priority == 1 && listed.folders[5].load_priority == 60);
    // Then the skipped folders, by priority and name.
    assert(listed.folders.size() == index + 8);
    assert(!strcmp(listed.folders[index].name, "off") &&
           listed.folders[index].state == ounce::PluginFolderState_AutoStartOff);
    std::map<std::string, ounce::PluginFolderState> rest;
    for (size_t at = index + 1; at < listed.folders.size(); at++)
        rest[listed.folders[at].name] = listed.folders[at].state;
    assert(rest["dir-nso"] == ounce::PluginFolderState_NoExecutable);
    assert(rest["empty"] == ounce::PluginFolderState_NoExecutable);
    assert(rest["named-differently"] == ounce::PluginFolderState_NoExecutable);
    assert(rest[std::string(63, 'L')] == ounce::PluginFolderState_NameTooLong);
    assert(rest["short"] == ounce::PluginFolderState_BadExecutable);
    assert(rest["zip"] == ounce::PluginFolderState_BadExecutable);
    assert(rest["cut"] == ounce::PluginFolderState_BadExecutable);
    // A bad file is not read past its header, and its toolbox.json is ignored.
    assert(!anyTouched("cut/toolbox.json"));

    // Only the files the loader asks for by name are opened.
    assert(!anyTouched(".offload") && !anyTouched("__MACOSX") && !anyTouched("._"));
    assert(!anyTouched("layeredfs") && !anyTouched(".nsp") && !anyTouched("loose"));
    assert(!anyTouched("other.nso") && !anyTouched(std::string(70, 'L').c_str()));
    for (const std::string& path : touched) {
        const std::string leaf = leafOf(path);
        assert(leaf == "toolbox.json" || leaf == leafOf(parentOf(path)) + ".nso");
    }
    // toolbox.json is read only when the .nso is there.
    assert(!anyTouched("named-differently/toolbox.json"));
}

void testListingLimits() {
    reset();
    // No plugin folder at all.
    erase("/kaihen/plugins");
    assert(list().rc == PathNotFound && list().folders.empty());

    reset();
    assert(R_SUCCEEDED(list().rc) && list().folders.empty());

    // More folders than fit: the ones that start first are kept.
    for (int index = 0; index < 40; index++) {
        const std::string name = "p" + std::to_string(100 + index);
        folder("/kaihen/plugins/" + name);
        file("/kaihen/plugins/" + name + "/" + name + ".nso");
        file("/kaihen/plugins/" + name + "/toolbox.json",
             "{\"load_priority\": " + std::to_string(40 - index) + "}");
    }
    const Listed listed = list(32);
    assert(listed.folders.size() == 32);
    assert(!strcmp(listed.folders[0].name, "p139") && !strcmp(listed.folders[31].name, "p108"));
}

} // namespace

int main() {
    testMigration();
    testMigrationEdges();
    testManyMigrations();
    testSingleMove();
    testListing();
    testListingLimits();
    return 0;
}
