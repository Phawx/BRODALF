/* A Windows command line as people type it. The rules every program splits
 * one by read \" as a quote mark that is part of the argument, so in
 *
 *     brodalf-cli backup my.brodalf "G:\" "Blue WD"
 *
 * the folder is not G:\ but G:" Blue, and WD a word on its own. No Windows
 * path can hold a quote mark, so inside a quoted argument that starts as a
 * path does ("X:\..." or "\\server\...") a \" with a space, a tab or
 * nothing after it is the end of the argument, its backslash the path's
 * last. Such a backslash is doubled here, which says so to
 * CommandLineToArgvW; everything else stays as it was typed. */
#ifndef BRODALF_WINARGS_H
#define BRODALF_WINARGS_H

#include <stdlib.h>
#include <wchar.h>

/* line with those backslashes doubled, malloc'd; NULL when out of memory. */
static wchar_t *winargs_paths(const wchar_t *line)
{
    size_t n = wcslen(line), o = 0, i = 0;
    wchar_t *out = malloc((2 * n + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    /* The program's own name first: up to its closing quote, or a space. */
    if (line[0] == L'"') {
        do out[o++] = line[i++];
        while (line[i] && line[i] != L'"');
        if (line[i]) out[o++] = line[i++];
    } else {
        while (line[i] && line[i] != L' ' && line[i] != L'\t') out[o++] = line[i++];
    }
    int quoted = 0;
    wchar_t start[3] = {0, 0, 0}; /* how the argument begins, as a program gets it */
    size_t len = 0;
    while (line[i]) {
        wchar_t c = line[i];
        if (!quoted && (c == L' ' || c == L'\t')) {
            len = 0;
            start[0] = start[1] = start[2] = 0;
            out[o++] = line[i++];
            continue;
        }
        if (c == L'"') {
            quoted = !quoted;
            out[o++] = line[i++];
            continue;
        }
        if (c != L'\\') {
            if (len < 3) start[len] = c;
            len++;
            out[o++] = line[i++];
            continue;
        }
        size_t run = 0;
        while (line[i + run] == L'\\') run++;
        int quote = line[i + run] == L'"';
        for (size_t k = 0; k < (quote ? (run + 1) / 2 : run); k++) {
            if (len < 3) start[len] = L'\\';
            len++;
        }
        for (size_t k = 0; k < run; k++) out[o++] = line[i++];
        if (!quote || run % 2 == 0) continue;
        wchar_t after = line[i + 1];
        int path = (((start[0] >= L'A' && start[0] <= L'Z') || (start[0] >= L'a' && start[0] <= L'z')) && start[1] == L':' &&
                    (start[2] == L'\\' || start[2] == L'/')) ||
                   (start[0] == L'\\' && start[1] == L'\\');
        if (quoted && path && (after == 0 || after == L' ' || after == L'\t')) {
            out[o++] = L'\\'; /* the quote after it now closes */
            continue;
        }
        if (len < 3) start[len] = L'"';
        len++;
        out[o++] = line[i++]; /* a quote mark that is part of it */
    }
    out[o] = 0;
    return out;
}

#endif
