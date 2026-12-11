/*
 * PTIconData -- the icon table (generated in PTIconData.c by tools/make_icons.py). C, portable.
 * Each entry is the SVG path data (the `d` attribute) of one Material icon, 24x24 viewBox.
 */
#ifndef PT_ICON_DATA_H
#define PT_ICON_DATA_H

typedef struct {
    const char *name;   /* Material icon name, e.g. "play_arrow" */
    const char *path;   /* SVG path data */
} PTIconEntry;

/* The table ends with an entry whose name is NULL. */
extern const PTIconEntry PTIconTable[];
extern const int PTIconTableCount;

#endif
