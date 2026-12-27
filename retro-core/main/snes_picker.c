/* See snes_picker.h */
#include "snes_picker.h"
#include "shared.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ROOT            RG_BASE_PATH_ROMS "/snes"
#define ROM_EXTENSIONS  "smc sfc swc fig zip"
#define SETTING_DIR     "SnesDir"
#define MAX_ENTRIES     1500
#define ARG_PARENT      (-2)

typedef struct
{
    char *name;
    bool is_dir;
} entry_t;

typedef struct
{
    entry_t *items;
    size_t count, capacity;
} list_t;

static int scan_cb(const rg_scandir_t *file, void *arg)
{
    list_t *list = arg;

    if (file->basename[0] == '.' || (!file->is_dir && !rg_extension_match(file->basename, ROM_EXTENSIONS)))
        return RG_SCANDIR_CONTINUE;
    if (list->count >= MAX_ENTRIES)
        return RG_SCANDIR_STOP;
    if (list->count == list->capacity)
    {
        size_t capacity = list->capacity + 64;
        entry_t *items = realloc(list->items, capacity * sizeof(entry_t));
        if (!items)
            return RG_SCANDIR_STOP;
        list->items = items;
        list->capacity = capacity;
    }
    char *name = strdup(file->basename);
    if (!name)
        return RG_SCANDIR_STOP;
    list->items[list->count++] = (entry_t){name, file->is_dir};
    return RG_SCANDIR_CONTINUE;
}

static int compare(const void *a, const void *b)
{
    const entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir)
        return x->is_dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

/* "[folder]" or the file name without its extension */
static char *make_label(const entry_t *entry)
{
    size_t len = strlen(entry->name);
    char *label = malloc(len + 3);
    if (!label)
        return NULL;
    if (entry->is_dir)
        sprintf(label, "[%s]", entry->name);
    else
    {
        strcpy(label, entry->name);
        char *dot = strrchr(label, '.');
        if (dot)
            *dot = 0;
    }
    return label;
}

char *snes_pick_rom(void)
{
    char dir[RG_PATH_MAX] = ROOT;
    char path[RG_PATH_MAX];

    char *saved = rg_settings_get_string(NS_GLOBAL, SETTING_DIR, ROOT);
    if (saved && strncmp(saved, ROOT, strlen(ROOT)) == 0 && rg_storage_stat(saved).is_dir)
        strlcpy(dir, saved, sizeof(dir));
    free(saved);

    for (;;)
    {
        list_t list = {0};
        bool at_root = strcmp(dir, ROOT) == 0;
        rg_storage_scandir(dir, scan_cb, &list, 0);
        if (list.count)
            qsort(list.items, list.count, sizeof(entry_t), compare);

        if (!list.count && at_root)
        {
            rg_gui_alert("SNES", "No ROMs in " ROOT);
            free(list.items);
            return NULL;
        }

        rg_gui_option_t *options = calloc(list.count + 2, sizeof(rg_gui_option_t));
        if (!options)
            RG_PANIC("Out of memory in the ROM picker");

        size_t n = 0;
        if (!at_root)
            options[n++] = (rg_gui_option_t){ARG_PARENT, "[..]", NULL, RG_DIALOG_FLAG_NORMAL, NULL};
        size_t first = n;
        for (size_t i = 0; i < list.count; i++)
        {
            char *label = make_label(&list.items[i]);
            if (label)
                options[n++] = (rg_gui_option_t){(intptr_t)i, label, NULL, RG_DIALOG_FLAG_NORMAL, NULL};
        }
        options[n] = (rg_gui_option_t)RG_DIALOG_END;

        intptr_t choice = rg_gui_dialog(at_root ? "SNES" : rg_basename(dir), options, 0);

        bool is_dir = false;
        path[0] = 0;
        if (choice >= 0 && choice < (intptr_t)list.count)
        {
            is_dir = list.items[choice].is_dir;
            snprintf(path, sizeof(path), "%s/%s", dir, list.items[choice].name);
        }

        for (size_t i = first; i < n; i++)
            free((char *)options[i].label);
        free(options);
        for (size_t i = 0; i < list.count; i++)
            free(list.items[i].name);
        free(list.items);

        if (path[0] && is_dir)
            strlcpy(dir, path, sizeof(dir));
        else if (path[0])
        {
            rg_settings_set_string(NS_GLOBAL, SETTING_DIR, dir);
            rg_settings_commit();
            return strdup(path);
        }
        else if (at_root)
            return NULL;
        else /* [..] or B: one folder up */
            *strrchr(dir, '/') = 0;
    }
}
