/* Kit part: a program's settings (GF_TABLE_SETTINGS, since 1.8) in two
 * folders under a temporary folder of this run's own: a plan with every
 * item kind and every value type, each value call and its refusals, the
 * window placement, grid and dock layouts, recent files and bookmarks, save
 * and reopen, two settings objects over the same files (a conflict and its
 * resolution, reload, a conflict copy), diagnostics and following a
 * window's activation. Every slot of the table is called.
 *
 * The folder is made fresh for each run (mkdtemp, or a process-numbered
 * name under GetTempPath on Windows) and removed with everything in it at
 * the end, so runs side by side (ctest -j) never share or delete each
 * other's files, and nothing is left in the working directory. */

/* glibc declares mkdtemp only with it; macOS, the BSDs and MinGW declare it
 * regardless. Must precede every include. */
#define _DEFAULT_SOURCE 1

#include "gf_conformance_internal.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define KIT_PATH_SIZE 1024u

/* The run's folder and the plan's two folders inside it. */
static char kit_root[KIT_PATH_SIZE];
static char kit_roaming[KIT_PATH_SIZE];
static char kit_local[KIT_PATH_SIZE];

#if defined(_WIN32)

/* A new folder under the temporary directory, named for this process and a
 * counter: CreateDirectory fails on a name that exists, so the first name
 * it makes is this run's alone. */
static int make_kit_root(void) {
    char base[MAX_PATH + 1];
    const DWORD length = GetTempPathA((DWORD)sizeof(base), base);
    if (length == 0u || length >= sizeof(base)) return 0;
    /* GUI.Forms paths take '/' only (stxlib::Path refuses '\\'); Windows takes both. */
    for (char* at = base; *at != '\0'; ++at) {
        if (*at == '\\') *at = '/';
    }
    for (unsigned attempt = 0u; attempt < 1000u; ++attempt) {
        /* A DWORD is 32 bits, as unsigned is on Windows. */
        const int written = snprintf(kit_root, sizeof(kit_root), "%sgf-kit-settings-%u-%u", base,
                                     (unsigned)GetCurrentProcessId(), attempt);
        if (written <= 0 || (size_t)written >= sizeof(kit_root)) return 0;
        if (CreateDirectoryA(kit_root, NULL)) return 1;
        if (GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    }
    return 0;
}

/* Removes `path` and everything under it; nonzero when all of it went. */
/* recursion-bound: the settings folders' depth (root, roaming or local, their files). */
static int remove_tree(const char* path) {
    char pattern[KIT_PATH_SIZE];
    const int written = snprintf(pattern, sizeof(pattern), "%s\\*", path);
    if (written <= 0 || (size_t)written >= sizeof(pattern)) return 0;
    int removed = 1;
    WIN32_FIND_DATAA found;
    const HANDLE search = FindFirstFileA(pattern, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(found.cFileName, ".") == 0 || strcmp(found.cFileName, "..") == 0) continue;
            char child[KIT_PATH_SIZE];
            const int child_written = snprintf(child, sizeof(child), "%s\\%s", path, found.cFileName);
            if (child_written <= 0 || (size_t)child_written >= sizeof(child)) {
                removed = 0;
                continue;
            }
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                removed = remove_tree(child) && removed;
            } else if (!DeleteFileA(child)) {
                removed = 0;
            }
        } while (FindNextFileA(search, &found));
        (void)FindClose(search);
    }
    return RemoveDirectoryA(path) && removed;
}

#else

/* A new folder under $TMPDIR (or /tmp), made by mkdtemp: its name is this
 * run's alone. */
static int make_kit_root(void) {
    const char* base = getenv("TMPDIR");
    if (base == NULL || base[0] == '\0') base = "/tmp";
    const size_t base_length = strlen(base);
    const char* separator = base_length > 0u && base[base_length - 1u] == '/' ? "" : "/";
    const int written = snprintf(kit_root, sizeof(kit_root), "%s%sgf-kit-settings-XXXXXX", base, separator);
    if (written <= 0 || (size_t)written >= sizeof(kit_root)) return 0;
    return mkdtemp(kit_root) != NULL;
}

/* Removes `path` and everything under it; nonzero when all of it went. */
/* recursion-bound: the settings folders' depth (root, roaming or local, their files). */
static int remove_tree(const char* path) {
    int removed = 1;
    DIR* const folder = opendir(path);
    if (folder != NULL) {
        const struct dirent* entry = NULL;
        while ((entry = readdir(folder)) != NULL) {
            if (strcmp((*entry).d_name, ".") == 0 || strcmp((*entry).d_name, "..") == 0) continue;
            char child[KIT_PATH_SIZE];
            const int written = snprintf(child, sizeof(child), "%s/%s", path, (*entry).d_name);
            if (written <= 0 || (size_t)written >= sizeof(child)) {
                removed = 0;
                continue;
            }
            struct stat facts;
            if (lstat(child, &facts) == 0 && S_ISDIR(facts.st_mode)) {
                removed = remove_tree(child) && removed;
            } else if (unlink(child) != 0) {
                removed = 0;
            }
        }
        (void)closedir(folder);
    }
    return rmdir(path) == 0 && removed;
}

#endif

/* Makes this run's folder and names the plan's two inside it. */
static int make_kit_folders(void) {
    if (!make_kit_root()) return 0;
    const int roaming = snprintf(kit_roaming, sizeof(kit_roaming), "%s/roaming", kit_root);
    const int local = snprintf(kit_local, sizeof(kit_local), "%s/local", kit_root);
    if (roaming <= 0 || (size_t)roaming >= sizeof(kit_roaming) || local <= 0 ||
        (size_t)local >= sizeof(kit_local)) {
        (void)remove_tree(kit_root);
        return 0;
    }
    return 1;
}

static gf_settings_item item_record(gf_settings_item_kind kind, const char* name, uint64_t maximum) {
    gf_settings_item made;
    memset(&made, 0, sizeof(made));
    made.struct_size = (uint32_t)sizeof(made);
    made.kind = kind;
    made.name = gf_kit_text(name);
    made.maximum = maximum;
    return made;
}

static gf_settings_key key_record(gf_settings_value_type type, const char* key) {
    gf_settings_key made;
    memset(&made, 0, sizeof(made));
    made.struct_size = (uint32_t)sizeof(made);
    made.type = type;
    made.key = gf_kit_text(key);
    return made;
}

typedef struct kit_plan {
    gf_settings_item items[5];
    gf_settings_key keys[5];
    gf_settings_plan plan;
} kit_plan;

static void make_plan(kit_plan* made) {
    memset(made, 0, sizeof(*made));
    (*made).items[0] = item_record(GF_SETTINGS_ITEM_WINDOW, "main", 0u);
    (*made).items[1] = item_record(GF_SETTINGS_ITEM_GRID, "files", 0u);
    (*made).items[2] = item_record(GF_SETTINGS_ITEM_DOCK_LAYOUT, "ide", 0u);
    (*made).items[3] = item_record(GF_SETTINGS_ITEM_RECENT_FILES, "documents", 2u);
    (*made).items[4] = item_record(GF_SETTINGS_ITEM_BOOKMARKS, "help", 0u);
    (*made).keys[0] = key_record(GF_SETTINGS_VALUE_BOOLEAN, "grid.lines");
    (*made).keys[0].boolean_default = 1u;
    (*made).keys[1] = key_record(GF_SETTINGS_VALUE_INTEGER, "brush.size");
    (*made).keys[1].integer_minimum = 1;
    (*made).keys[1].integer_maximum = 64;
    (*made).keys[1].integer_default = 4;
    (*made).keys[2] = key_record(GF_SETTINGS_VALUE_REAL, "zoom");
    (*made).keys[2].real_minimum = 0.25;
    (*made).keys[2].real_maximum = 8.0;
    (*made).keys[2].real_default = 1.0;
    (*made).keys[3] = key_record(GF_SETTINGS_VALUE_TEXT, "theme");
    (*made).keys[3].maximum_bytes = 32u;
    (*made).keys[3].text_default = gf_kit_text("light");
    (*made).keys[4] = key_record(GF_SETTINGS_VALUE_TEXT_LIST, "palette.recent");
    (*made).keys[4].maximum_bytes = 16u;
    (*made).keys[4].maximum_items = 4u;
    (*made).plan.struct_size = (uint32_t)sizeof((*made).plan);
    (*made).plan.preferences_version = 1u;
    (*made).plan.identity = gf_kit_text("app.gui-forms.conformance-kit");
    (*made).plan.roaming_directory = gf_kit_text(kit_roaming);
    (*made).plan.local_directory = gf_kit_text(kit_local);
    (*made).plan.items = (*made).items;
    (*made).plan.item_count = 5u;
    (*made).plan.keys = (*made).keys;
    (*made).plan.key_count = 5u;
}

static gf_object open_settings(gf_kit* kit, const char* name) {
    kit_plan made;
    make_plan(&made);
    gf_object settings = 0u;
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_OK, name);
    return settings;
}

static void plan_refusals(gf_kit* kit) {
    kit_plan made;
    gf_object settings = 0u;
    make_plan(&made);
    made.plan.identity = gf_kit_text("planpaint");
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "an identity of one part is refused");
    make_plan(&made);
    made.items[1] = item_record(GF_SETTINGS_ITEM_WINDOW, "main", 0u);
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "a repeated item is refused");
    make_plan(&made);
    made.items[3].maximum = 0u;
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "a recent list of no paths is refused");
    make_plan(&made);
    made.keys[1].integer_default = 99;
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "a default outside its range is refused");
    make_plan(&made);
    made.keys[0].key = gf_kit_text("ribbon.mine");
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "a program key may not use the ribbon prefix");
    make_plan(&made);
    made.plan.local_directory = gf_kit_text("");
    gf_kit_status(kit, (*kit).settings.open(&made.plan, &settings), GF_STATUS_INVALID_ARGUMENT,
                  "one directory without the other is refused");
    gf_kit_check(kit, settings == 0u, "a refused open makes no object");
}

static void values(gf_kit* kit, gf_object settings) {
    uint32_t boolean = 0u;
    int64_t integer = 0;
    double real = 0.0;
    char text[64];
    uint64_t required = 0u;
    uint64_t count = 0u;
    gf_kit_status(kit, (*kit).settings.boolean(settings, gf_kit_text("grid.lines"), &boolean), GF_STATUS_OK,
                  "read a boolean");
    gf_kit_check(kit, boolean == 1u, "a boolean starts at its default");
    gf_kit_status(kit, (*kit).settings.set_boolean(settings, gf_kit_text("grid.lines"), 0u), GF_STATUS_OK,
                  "set a boolean");
    gf_kit_status(kit, (*kit).settings.set_boolean(settings, gf_kit_text("grid.lines"), 2u),
                  GF_STATUS_INVALID_ARGUMENT, "a boolean is 0 or 1");
    gf_kit_status(kit, (*kit).settings.integer(settings, gf_kit_text("grid.lines"), &integer), GF_STATUS_NOT_FOUND,
                  "a key read as another type is not found");
    gf_kit_status(kit, (*kit).settings.set_integer(settings, gf_kit_text("brush.size"), 9), GF_STATUS_OK,
                  "set an integer");
    gf_kit_status(kit, (*kit).settings.set_integer(settings, gf_kit_text("brush.size"), 65),
                  GF_STATUS_INVALID_ARGUMENT, "an integer outside its range is refused");
    gf_kit_status(kit, (*kit).settings.integer(settings, gf_kit_text("brush.size"), &integer), GF_STATUS_OK,
                  "read an integer");
    gf_kit_check(kit, integer == 9, "the integer reads back");
    gf_kit_status(kit, (*kit).settings.set_real(settings, gf_kit_text("zoom"), 2.5), GF_STATUS_OK, "set a real");
    gf_kit_status(kit, (*kit).settings.real(settings, gf_kit_text("zoom"), &real), GF_STATUS_OK, "read a real");
    gf_kit_check(kit, real == 2.5, "the real reads back");
    gf_kit_status(kit, (*kit).settings.text(settings, gf_kit_text("theme"), text, 2u, &required),
                  GF_STATUS_BUFFER_TOO_SMALL, "a short buffer is refused");
    gf_kit_check(kit, required == 5u, "the default text's size is given");
    gf_kit_status(kit, (*kit).settings.set_text(settings, gf_kit_text("theme"), gf_kit_text("dark")), GF_STATUS_OK,
                  "set a text");
    gf_kit_status(kit, (*kit).settings.text(settings, gf_kit_text("theme"), text, sizeof(text), &required),
                  GF_STATUS_OK, "read a text");
    gf_kit_check(kit, required == 4u && memcmp(text, "dark", 4u) == 0, "the text reads back");
    const gf_utf8_view colours[2] = {gf_kit_text("red"), gf_kit_text("teal")};
    gf_kit_status(kit, (*kit).settings.set_items(settings, gf_kit_text("palette.recent"), colours, 2u), GF_STATUS_OK,
                  "set a list");
    gf_kit_status(kit, (*kit).settings.set_items(settings, gf_kit_text("palette.recent"), NULL, 1u),
                  GF_STATUS_INVALID_ARGUMENT, "a list with items needs its array");
    gf_kit_status(kit, (*kit).settings.item_count(settings, gf_kit_text("palette.recent"), &count), GF_STATUS_OK,
                  "count a list");
    gf_kit_check(kit, count == 2u, "the list holds two items");
    gf_kit_status(kit, (*kit).settings.item_at(settings, gf_kit_text("palette.recent"), 1u, text, sizeof(text),
                                               &required),
                  GF_STATUS_OK, "read a list item");
    gf_kit_check(kit, required == 4u && memcmp(text, "teal", 4u) == 0, "the item reads back");
    gf_kit_status(kit, (*kit).settings.item_at(settings, gf_kit_text("palette.recent"), 2u, text, sizeof(text),
                                               &required),
                  GF_STATUS_NOT_FOUND, "an item past the list is not found");
    gf_kit_status(kit, (*kit).settings.reset(settings, gf_kit_text("zoom")), GF_STATUS_OK, "reset a key");
    gf_kit_status(kit, (*kit).settings.real(settings, gf_kit_text("zoom"), &real), GF_STATUS_OK, "read it again");
    gf_kit_check(kit, real == 1.0, "a reset key has its default");
    gf_kit_status(kit, (*kit).settings.reset(settings, gf_kit_text("nothing")), GF_STATUS_NOT_FOUND,
                  "an undeclared key is not found");
}

static gf_window_placement placement_record(double x) {
    gf_window_placement made;
    memset(&made, 0, sizeof(made));
    made.struct_size = (uint32_t)sizeof(made);
    made.state = GF_WINDOW_PLACEMENT_MAXIMIZED;
    made.x = x;
    made.y = 40.0;
    made.width = 800.0;
    made.height = 600.0;
    made.monitor_id = gf_kit_text("display 2");
    return made;
}

static double placement_x(gf_kit* kit, gf_object settings) {
    gf_window_placement read;
    memset(&read, 0, sizeof(read));
    read.struct_size = (uint32_t)sizeof(read);
    char text[32];
    uint64_t required = 0u;
    gf_kit_status(kit, (*kit).settings.window_placement(settings, gf_kit_text("main"), &read, text, sizeof(text),
                                                        &required),
                  GF_STATUS_OK, "read the placement");
    return read.x;
}

static void items(gf_kit* kit, gf_object settings, gf_object grid, gf_object workspace) {
    gf_window_placement read;
    memset(&read, 0, sizeof(read));
    read.struct_size = (uint32_t)sizeof(read);
    char text[64];
    uint64_t required = 0u;
    uint64_t count = 0u;
    uint32_t restored = 0u;
    gf_kit_status(kit, (*kit).settings.window_placement(settings, gf_kit_text("main"), &read, text, sizeof(text),
                                                        &required),
                  GF_STATUS_NOT_FOUND, "no placement is kept at first");
    gf_window_placement placement = placement_record(10.0);
    gf_kit_status(kit, (*kit).settings.set_window_placement(settings, gf_kit_text("main"), &placement), GF_STATUS_OK,
                  "keep a placement");
    gf_kit_status(kit, (*kit).settings.window_placement(settings, gf_kit_text("main"), &read, text, sizeof(text),
                                                        &required),
                  GF_STATUS_OK, "read the placement");
    gf_kit_check(kit, read.x == 10.0 && read.width == 800.0 && read.state == GF_WINDOW_PLACEMENT_MAXIMIZED &&
                          gf_kit_view_equals(read.monitor_id, "display 2"),
                 "the placement reads back");
    placement.width = 0.0;
    gf_kit_status(kit, (*kit).settings.set_window_placement(settings, gf_kit_text("main"), &placement),
                  GF_STATUS_INVALID_ARGUMENT, "an empty rectangle is refused");
    gf_kit_status(kit, (*kit).settings.set_window_placement(settings, gf_kit_text("other"), &placement),
                  GF_STATUS_INVALID_ARGUMENT, "the record is checked first");

    gf_kit_status(kit, (*kit).settings.keep_grid_layout(settings, gf_kit_text("files"), grid), GF_STATUS_OK,
                  "keep a grid layout");
    gf_kit_status(kit, (*kit).settings.keep_grid_layout(settings, gf_kit_text("files"), workspace),
                  GF_STATUS_WRONG_HANDLE_KIND, "a workspace is not a grid");
    gf_kit_status(kit, (*kit).settings.restore_grid_layout(settings, gf_kit_text("files"), grid, &restored),
                  GF_STATUS_OK, "restore the grid layout");
    gf_kit_check(kit, restored == 1u, "the grid layout is restored");
    gf_kit_status(kit, (*kit).settings.keep_dock_layout(settings, gf_kit_text("ide"), workspace), GF_STATUS_OK,
                  "keep a dock layout");
    gf_kit_status(kit, (*kit).settings.restore_dock_layout(settings, gf_kit_text("ide"), workspace, &restored),
                  GF_STATUS_OK, "restore the dock layout");
    gf_kit_check(kit, restored == 1u, "the dock layout is restored");
    gf_kit_status(kit, (*kit).settings.restore_dock_layout(settings, gf_kit_text("files"), workspace, &restored),
                  GF_STATUS_NOT_FOUND, "a grid's name is no dock layout's");

    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("documents"), gf_kit_text("C:\\a.txt")),
                  GF_STATUS_OK, "add a recent file");
    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("documents"), gf_kit_text("/b.txt")),
                  GF_STATUS_OK, "add another");
    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("documents"), gf_kit_text("c:/A.txt")),
                  GF_STATUS_OK, "add the first again");
    gf_kit_status(kit, (*kit).settings.recent_file_count(settings, gf_kit_text("documents"), &count), GF_STATUS_OK,
                  "count the recent files");
    gf_kit_check(kit, count == 2u, "the same file is listed once");
    gf_kit_status(kit, (*kit).settings.recent_file_at(settings, gf_kit_text("documents"), 0u, text, sizeof(text),
                                                      &required),
                  GF_STATUS_OK, "read the latest");
    gf_kit_check(kit, required == 8u && memcmp(text, "c:/A.txt", 8u) == 0, "the latest is first");
    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("documents"), gf_kit_text("/c.txt")),
                  GF_STATUS_OK, "add a third");
    gf_kit_status(kit, (*kit).settings.recent_file_count(settings, gf_kit_text("documents"), &count), GF_STATUS_OK,
                  "count again");
    gf_kit_check(kit, count == 2u, "the oldest drops past the maximum");
    gf_kit_status(kit, (*kit).settings.remove_recent_file(settings, gf_kit_text("documents"), gf_kit_text("/c.txt")),
                  GF_STATUS_OK, "remove a recent file");
    gf_kit_status(kit, (*kit).settings.recent_file_at(settings, gf_kit_text("documents"), 1u, text, sizeof(text),
                                                      &required),
                  GF_STATUS_NOT_FOUND, "the removed file is gone");
    gf_kit_status(kit, (*kit).settings.clear_recent_files(settings, gf_kit_text("documents")), GF_STATUS_OK,
                  "clear the recent files");
    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("documents"), gf_kit_text("")),
                  GF_STATUS_INVALID_ARGUMENT, "an empty path is refused");
    gf_kit_status(kit, (*kit).settings.add_recent_file(settings, gf_kit_text("history"), gf_kit_text("/x")),
                  GF_STATUS_NOT_FOUND, "an undeclared list is not found");

    const gf_utf8_view ids[2] = {gf_kit_text("intro"), gf_kit_text("drawing/brushes")};
    gf_kit_status(kit, (*kit).settings.set_bookmarks(settings, gf_kit_text("help"), ids, 2u), GF_STATUS_OK,
                  "set bookmarks");
    gf_kit_status(kit, (*kit).settings.bookmark_count(settings, gf_kit_text("help"), &count), GF_STATUS_OK,
                  "count the bookmarks");
    gf_kit_check(kit, count == 2u, "two bookmarks");
    gf_kit_status(kit, (*kit).settings.bookmark_at(settings, gf_kit_text("help"), 1u, text, sizeof(text), &required),
                  GF_STATUS_OK, "read a bookmark");
    gf_kit_check(kit, required == 15u && memcmp(text, "drawing/brushes", 15u) == 0, "the bookmark reads back");
    gf_kit_status(kit, (*kit).settings.bookmark_at(settings, gf_kit_text("help"), 2u, text, sizeof(text), &required),
                  GF_STATUS_NOT_FOUND, "a bookmark past the list is not found");
}

static void copies(gf_kit* kit, gf_object first, gf_object window) {
    uint64_t count = 0u;
    uint32_t adopted = 0u;
    gf_object second = open_settings(kit, "open a second settings object over the same files");
    gf_kit_status(kit, (*kit).settings.follow_activation(second, window), GF_STATUS_OK,
                  "the second follows the window's activation");
    gf_kit_status(kit, (*kit).settings.follow_activation(second, first), GF_STATUS_WRONG_HANDLE_KIND,
                  "a settings object is not a window");
    gf_window_placement mine = placement_record(20.0);
    gf_window_placement theirs = placement_record(30.0);
    gf_kit_status(kit, (*kit).settings.set_window_placement(second, gf_kit_text("main"), &mine), GF_STATUS_OK,
                  "the second moves main");
    gf_kit_status(kit, (*kit).settings.set_window_placement(first, gf_kit_text("main"), &theirs), GF_STATUS_OK,
                  "the first moves main too");
    gf_kit_status(kit, (*kit).settings.save(first), GF_STATUS_OK, "the first saves");
    gf_kit_status(kit, (*kit).settings.save(second), GF_STATUS_OK, "the second saves");
    gf_kit_status(kit, (*kit).settings.conflict_count(second, &count), GF_STATUS_OK, "count the conflicts");
    gf_kit_check(kit, count == 1u, "the second's change is a conflict");
    gf_kit_status(kit, (*kit).settings.resolve_conflicts(second, 7u), GF_STATUS_INVALID_ARGUMENT,
                  "an unknown resolution is refused");
    gf_kit_status(kit, (*kit).settings.resolve_conflicts(second, GF_SETTINGS_USE_MINE), GF_STATUS_OK, "use mine");
    gf_kit_status(kit, (*kit).settings.reload_if_changed(first, &adopted), GF_STATUS_OK, "the first reloads");
    gf_kit_check(kit, adopted == 1u && placement_x(kit, first) == 20.0, "the first adopts the second's value");
    gf_kit_status(kit, (*kit).settings.stop_following(second), GF_STATUS_OK, "the second stops following");

    gf_window_placement later = placement_record(40.0);
    gf_window_placement other = placement_record(50.0);
    gf_kit_status(kit, (*kit).settings.set_window_placement(first, gf_kit_text("main"), &later), GF_STATUS_OK,
                  "the first moves main again");
    gf_kit_status(kit, (*kit).settings.set_window_placement(second, gf_kit_text("main"), &other), GF_STATUS_OK,
                  "the second moves main again");
    gf_kit_status(kit, (*kit).settings.save(second), GF_STATUS_OK, "the second saves first now");
    gf_kit_status(kit, (*kit).settings.save(first), GF_STATUS_OK, "the first saves");
    gf_kit_status(kit, (*kit).settings.finish(first), GF_STATUS_OK, "the first finishes with a conflict left");
    gf_kit_status(kit, (*kit).settings.finish(second), GF_STATUS_OK, "the second finishes");
    gf_kit_status(kit, (*kit).objects.release(second), GF_STATUS_OK, "release the second");

    gf_object third = open_settings(kit, "open a third");
    gf_kit_status(kit, (*kit).settings.conflict_copy_count(third, &count), GF_STATUS_OK, "count conflict copies");
    gf_kit_check(kit, count == 1u, "the first's unsettled change waits in a conflict copy");
    gf_kit_status(kit, (*kit).settings.adopt_conflict_copies(third), GF_STATUS_OK, "adopt the copy");
    gf_kit_check(kit, placement_x(kit, third) == 40.0, "adopting brings the change back");
    gf_kit_status(kit, (*kit).settings.discard_conflict_copies(third), GF_STATUS_OK, "discarding none succeeds");
    gf_kit_status(kit, (*kit).settings.diagnostic_count(third, &count), GF_STATUS_OK, "count diagnostics");
    gf_settings_diagnostic diagnostic;
    memset(&diagnostic, 0, sizeof(diagnostic));
    diagnostic.struct_size = (uint32_t)sizeof(diagnostic);
    char text[64];
    uint64_t required = 0u;
    gf_kit_status(kit, (*kit).settings.diagnostic_at(third, count, &diagnostic, text, sizeof(text), &required),
                  GF_STATUS_NOT_FOUND, "a diagnostic past the count is not found");
    if (count > 0u) {
        gf_kit_status(kit, (*kit).settings.diagnostic_at(third, 0u, &diagnostic, text, sizeof(text), &required),
                      GF_STATUS_OK, "read a diagnostic");
    }
    gf_kit_status(kit, (*kit).objects.release(third), GF_STATUS_OK, "release the third");
}

void gf_kit_settings(gf_kit* kit) {
    const int folders = make_kit_folders();
    gf_kit_check(kit, folders, "make this run's own temporary settings folder");
    if (!folders) return;
    plan_refusals(kit);
    const gf_object grid = gf_kit_create(kit, "data_grid_view", "kit.settings.grid");
    const gf_object workspace = gf_kit_create(kit, "dock_workspace", "kit.settings.workspace");
    gf_object window = 0u;
    gf_kit_status(kit, (*kit).windows.create(grid, &window), GF_STATUS_OK, "make the grid's window");
    gf_object settings = open_settings(kit, "open settings in the kit's folders");
    values(kit, settings);
    items(kit, settings, grid, workspace);
    gf_kit_status(kit, (*kit).settings.save(settings), GF_STATUS_OK, "save everything");
    gf_kit_status(kit, (*kit).objects.release(settings), GF_STATUS_OK, "release the settings");
    settings = open_settings(kit, "open them again");
    int64_t integer = 0;
    gf_kit_status(kit, (*kit).settings.integer(settings, gf_kit_text("brush.size"), &integer), GF_STATUS_OK,
                  "read the saved integer");
    gf_kit_check(kit, integer == 9 && placement_x(kit, settings) == 10.0, "the saved values read back");
    copies(kit, settings, window);
    gf_kit_status(kit, (*kit).objects.release(settings), GF_STATUS_OK, "release the reopened settings");
    gf_kit_status(kit, (*kit).settings.save(settings), GF_STATUS_STALE_HANDLE, "a released object is stale");
    gf_kit_status(kit, (*kit).objects.release(window), GF_STATUS_OK, "release the grid's window");
    gf_kit_status(kit, (*kit).objects.release(workspace), GF_STATUS_OK, "release the workspace");
    gf_kit_status(kit, (*kit).objects.release(grid), GF_STATUS_OK, "release the grid");
    /* Every settings object is released, so nothing holds the files. */
    gf_kit_check(kit, remove_tree(kit_root), "remove the temporary settings folder and its files");
}
