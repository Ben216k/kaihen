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

// Plugin file checks: incomplete NSOs, plugin-status.txt, plugin folder
// names, toolbox.json parsing and start order.
#include <assert.h>
#include <string.h>

#include "../source/plugin_image.hpp"

namespace {

void testNso() {
    u8 header[ounce::NsoHeaderSize] = {};
    assert(!ounce::isCompleteNso(header, 0x1000));
    memcpy(header, "NSO0", 4);
    const u32 offsets[3] = {0x100, 0x400, 0x800};
    const u32 sizes[3] = {0x300, 0x400, 0x123};
    for (u32 segment = 0; segment < 3; segment++) {
        memcpy(header + 0x10 + segment * 0x10, &offsets[segment], 4);
        memcpy(header + 0x60 + segment * 4, &sizes[segment], 4);
    }
    assert(ounce::isCompleteNso(header, 0x923));
    assert(!ounce::isCompleteNso(header, 0x922));
    assert(!ounce::isCompleteNso(header, 0x80));
    // The sum does not wrap.
    const u32 large = 0xFFFFFFFF;
    memcpy(header + 0x60, &large, 4);
    assert(!ounce::isCompleteNso(header, 0x923));
}

void testStatusFile() {
    const char text[] =
        "first: running\n"
        "broken: not started (stage 2, result 00000202)\n"
        "second: running; HEN lists its service\n"
        "a-name-too-long-for-the-buffer: running\n"
        "off: not started: auto_start is false in its toolbox.json\n"
        "empty: not started: no <name>.nso in its folder\n"
        "stuck: not started: its .nso could not be moved into its folder\n"
        "bad: not started: <name>.nso is incomplete or not an NSO\n"
        "refused: not started: the system could not load it\n"
        "third: running, but not ready after 5 seconds; its service is not listed";
    const char* cursor = text;
    const char* end = text + sizeof(text) - 1;
    char name[16];
    assert(ounce::nextStartedPlugin(&cursor, end, name, sizeof(name)) && !strcmp(name, "first"));
    assert(ounce::nextStartedPlugin(&cursor, end, name, sizeof(name)) && !strcmp(name, "second"));
    assert(ounce::nextStartedPlugin(&cursor, end, name, sizeof(name)) && !strcmp(name, "third"));
    assert(!ounce::nextStartedPlugin(&cursor, end, name, sizeof(name)));
}

void testNames() {
    assert(ounce::samePluginName("Foo-1", "foo-1"));
    assert(ounce::samePluginName("", ""));
    assert(!ounce::samePluginName("foo", "foo2"));
    assert(!ounce::samePluginName("foo2", "foo"));
    assert(!ounce::samePluginName("foo[", "foo{"));
}

void testStatusLimits() {
    static char text[ounce::MaxStatusSize + 1];
    memset(text, 'a', sizeof(text));
    assert(ounce::isCompletePluginStatus(text, 0));
    assert(ounce::isCompletePluginStatus(text, ounce::MaxStatusSize - 1));
    assert(!ounce::isCompletePluginStatus(text, ounce::MaxStatusSize));
    memset(text, '\n', ounce::MaxStatusPlugins);
    assert(ounce::isCompletePluginStatus(text, ounce::MaxStatusPlugins - 1));
    assert(!ounce::isCompletePluginStatus(text, ounce::MaxStatusPlugins));
}

void testFolderNames() {
    assert(ounce::isHiddenPluginEntry(".DS_Store"));
    assert(ounce::isHiddenPluginEntry("._sys-clk.nso"));
    assert(ounce::isHiddenPluginEntry(".offload"));
    assert(ounce::isHiddenPluginEntry("."));
    assert(ounce::isHiddenPluginEntry(".."));
    assert(ounce::isHiddenPluginEntry("__MACOSX"));
    assert(ounce::isHiddenPluginEntry("__macosx"));
    assert(!ounce::isHiddenPluginEntry("sys-clk"));
    assert(!ounce::isHiddenPluginEntry("__MACOSX2"));

    assert(ounce::nsoStemLength("sys-clk.nso") == 7);
    assert(ounce::nsoStemLength("SYS-CLK.NSO") == 7);
    assert(ounce::nsoStemLength("a.nso") == 1);
    assert(ounce::nsoStemLength(".nso") == 0);
    assert(ounce::nsoStemLength("sys-clk.nsp") == 0);
    assert(ounce::nsoStemLength("sys-clk") == 0);
    assert(ounce::nsoStemLength("nso") == 0);
    assert(ounce::nsoStemLength("x.nso.bak") == 0);

    char path[48];
    assert(ounce::pluginFilePath(path, sizeof(path), "", "ovll", ".nso"));
    assert(!strcmp(path, "/kaihen/plugins/ovll/ovll.nso"));
    assert(ounce::pluginFilePath(path, sizeof(path), "@Sdcard:", "ovll", ".nsp"));
    assert(!strcmp(path, "@Sdcard:/kaihen/plugins/ovll/ovll.nsp"));
    // 16 + 7 + 1 + 7 + 4 = 35 characters and the NUL.
    assert(ounce::pluginFilePath(path, 36, "", "sys-clk", ".nso"));
    assert(!ounce::pluginFilePath(path, 35, "", "sys-clk", ".nso") && !path[0]);

    assert(ounce::comparePluginNames("Alpha", "alpha") == 0);
    assert(ounce::comparePluginNames("alpha", "Beta") < 0);
    assert(ounce::comparePluginNames("beta", "ALPHA") > 0);
    assert(ounce::comparePluginNames("a", "ab") < 0);
}

ounce::PluginToolbox parse(const char* text) {
    ounce::PluginToolbox toolbox;
    toolbox.auto_start = false;
    toolbox.load_priority = -7;
    ounce::parsePluginToolbox(text, strlen(text), &toolbox);
    return toolbox;
}

bool isDefault(const ounce::PluginToolbox& toolbox) {
    return toolbox.auto_start && !toolbox.requires_reboot && toolbox.load_priority == 50;
}

void testToolbox() {
    ounce::PluginToolbox toolbox;
    assert(isDefault(toolbox));
    const char full[] = "{\"auto_start\": false, \"requires_reboot\": true, \"load_priority\": 10}";
    assert(ounce::parsePluginToolbox(full, strlen(full), &toolbox));
    assert(!toolbox.auto_start && toolbox.requires_reboot && toolbox.load_priority == 10);

    // Missing keys keep their defaults.
    assert(isDefault(parse("{}")));
    assert(isDefault(parse(" \r\n{ }\n")));
    toolbox = parse("{\"load_priority\": 5}");
    assert(toolbox.auto_start && !toolbox.requires_reboot && toolbox.load_priority == 5);
    toolbox = parse("{\"auto_start\":false}");
    assert(!toolbox.auto_start && toolbox.load_priority == 50);

    // Unknown keys of any type are skipped, including nested values.
    toolbox = parse("{\n"
                    "    \"name\": \"sys-clk \\\"}\\\\\",\n"
                    "    \"tid\": \"00FF0000636C6BFF\",\n"
                    "    \"list\": [1, {\"auto_start\": true}, \"]\"],\n"
                    "    \"nested\": {\"load_priority\": 1},\n"
                    "    \"other\": null,\n"
                    "    \"auto_start\": false,\n"
                    "    \"load_priority\": 90\n"
                    "}\n");
    assert(!toolbox.auto_start && toolbox.load_priority == 90);

    // A value of another type keeps that key's default.
    toolbox = parse("{\"auto_start\": \"false\", \"load_priority\": \"5\"}");
    assert(isDefault(toolbox));
    toolbox = parse("{\"auto_start\": 0, \"load_priority\": 5.5, \"requires_reboot\": 1}");
    assert(isDefault(toolbox));
    toolbox = parse("{\"load_priority\": 1e2}");
    assert(isDefault(toolbox));
    toolbox = parse("{\"auto_start\": null}");
    assert(isDefault(toolbox));

    // Negative values, and values clamped to s32.
    assert(parse("{\"load_priority\": -3}").load_priority == -3);
    assert(parse("{\"load_priority\": 0}").load_priority == 0);
    assert(parse("{\"load_priority\": 99999999999999999999}").load_priority == 0x7FFFFFFF);
    assert(parse("{\"load_priority\": -99999999999999999999}").load_priority == -0x7FFFFFFF);
    assert(isDefault(parse("{\"load_priority\": -}")));

    // The last of a repeated key wins.
    assert(parse("{\"load_priority\": 1, \"load_priority\": 2}").load_priority == 2);

    // A byte order mark is allowed.
    assert(!parse("\xEF\xBB\xBF{\"auto_start\": false}").auto_start);

    // Anything that is not a single object uses all defaults.
    const char* const broken[] = {
        "",
        "   ",
        "[]",
        "{",
        "{\"auto_start\": false",
        "{\"auto_start\": false,}",
        "{\"auto_start\" false}",
        "{auto_start: false}",
        "{\"auto_start\": false} {}",
        "{\"auto_start\": false} x",
        "{\"auto_start\": false \"load_priority\": 1}",
        "{\"name\": \"unterminated}",
        "{\"name\": \"bad\\",
        "{\"list\": [1, 2}",
        "{\"auto_start\": }",
        "\xEF\xBB{}",
    };
    for (const char* text : broken) assert(isDefault(parse(text)));

    // A control character inside a string.
    const char tab[] = "{\"na\tme\": 1, \"auto_start\": false}";
    assert(isDefault(parse(tab)));

    // Only the given size is parsed.
    const char cut[] = "{\"auto_start\": false}garbage";
    assert(ounce::parsePluginToolbox(cut, 21, &toolbox) && !toolbox.auto_start);
}

ounce::PluginFolder folder(const char* name, s32 priority,
                           ounce::PluginFolderState state = ounce::PluginFolderState_Start) {
    ounce::PluginFolder result = {};
    strncpy(result.name, name, sizeof(result.name) - 1);
    result.load_priority = priority;
    result.state = state;
    return result;
}

void testOrder() {
    ounce::PluginFolder list[4];
    u32 count = 0;
    ounce::insertPluginFolder(list, &count, 4, folder("zeta", 50));
    ounce::insertPluginFolder(list, &count, 4, folder("off", 0, ounce::PluginFolderState_AutoStartOff));
    ounce::insertPluginFolder(list, &count, 4, folder("Alpha", 50));
    ounce::insertPluginFolder(list, &count, 4, folder("late", 90));
    assert(count == 4);
    assert(!strcmp(list[0].name, "Alpha") && !strcmp(list[1].name, "zeta"));
    assert(!strcmp(list[2].name, "late") && !strcmp(list[3].name, "off"));

    // A full list drops the entry that starts last (here, the disabled one).
    ounce::insertPluginFolder(list, &count, 4, folder("first", -5));
    assert(count == 4 && !strcmp(list[0].name, "first") && !strcmp(list[3].name, "late"));
    // A folder that would start after every entry is not added.
    ounce::insertPluginFolder(list, &count, 4, folder("later", 91));
    assert(count == 4 && !strcmp(list[3].name, "late"));
    ounce::insertPluginFolder(list, &count, 4, folder("beta", 50));
    assert(!strcmp(list[0].name, "first") && !strcmp(list[1].name, "Alpha"));
    assert(!strcmp(list[2].name, "beta") && !strcmp(list[3].name, "zeta"));

    // Names that differ only in case keep the order they came in.
    count = 0;
    ounce::insertPluginFolder(list, &count, 4, folder("same", 1));
    ounce::insertPluginFolder(list, &count, 4, folder("SAME", 1));
    assert(count == 2 && !strcmp(list[0].name, "same") && !strcmp(list[1].name, "SAME"));

    // No room at all.
    count = 0;
    ounce::insertPluginFolder(list, &count, 0, folder("any", 1));
    assert(count == 0);
}

} // namespace

int main() {
    testNso();
    testStatusFile();
    testNames();
    testStatusLimits();
    testFolderNames();
    testToolbox();
    testOrder();
    return 0;
}
