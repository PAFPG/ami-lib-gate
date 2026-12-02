#include "flow_output_utils.h"
#include "shim_api.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int is_token_char(unsigned char c) {
    return (isalnum(c) || c == '_' || c == '.' || c == '-' || c == '<' ||
            c == '>');
}

static int is_hex_char(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static int token_has_library_suffix(const char* text, size_t len) {
    const char suffix[] = ".library";
    size_t     s_len = sizeof(suffix) - 1u;
    if (!text || len < s_len)
        return 0;
    return memcmp(text + (len - s_len), suffix, s_len) == 0 ? 1 : 0;
}

static size_t emit_colored_span(FILE* out, const char* color, const char* text,
                                size_t start, size_t len) {
    if (len == 0)
        return 0;
    fputs(flow_color_code(color), out);
    fwrite(text + start, 1u, len, out);
    fputs(flow_color_code(FLOW_CLR_RESET), out);
    return len;
}

static void emit_trace_with_semantic_colors(const char* line) {
    size_t i = 0;
    size_t len;

    if (!line) {
        return;
    }

    len = strlen(line);
    while (i < len) {
        if ((i + 6u) <= len && strncmp(line + i, "[WARN]", 6) == 0) {
            i += emit_colored_span(stderr, FLOW_CLR_BRIGHT_RED, line, i, 6u);
            continue;
        }
        if ((i + 7u) <= len && strncmp(line + i, "[ERROR]", 7) == 0) {
            i += emit_colored_span(stderr, FLOW_CLR_BRIGHT_RED, line, i, 7u);
            continue;
        }
        if ((i + 13u) <= len && strncmp(line + i, "<missing-lvo>", 13) == 0) {
            i += emit_colored_span(stderr, FLOW_CLR_BRIGHT_RED, line, i, 13u);
            continue;
        }

        if ((i + 3u) < len && (line[i] == 'A' || line[i] == 'D') &&
            line[i + 1] >= '0' && line[i + 1] <= '7' && line[i + 2] == '=') {
            size_t j = i + 3u;
            fwrite(line + i, 1u, 3u, stderr);
            if ((j + 2u) < len && line[j] == '0' &&
                (line[j + 1] == 'x' || line[j + 1] == 'X')) {
                j += 2u;
            }
            while (j < len && is_hex_char((unsigned char)line[j])) {
                j++;
            }
            if (j > (i + 3u)) {
                emit_colored_span(stderr, FLOW_CLR_BRIGHT_BLUE, line, i + 3u,
                                  j - (i + 3u));
            }
            i = j;
            continue;
        }

        if ((i + 2u) < len && line[i] == '@' && line[i + 1] == ' ') {
            size_t j = i + 2u;
            fwrite(line + i, 1u, 2u, stderr);
            while (j < len && is_token_char((unsigned char)line[j])) {
                j++;
            }
            if (j > (i + 2u)) {
                emit_colored_span(stderr, FLOW_CLR_BLUE, line, i + 2u, j - (i + 2u));
            }
            i = j;
            continue;
        }

        if (isalpha((unsigned char)line[i])) {
            size_t j = i;
            while (j < len && is_token_char((unsigned char)line[j])) {
                j++;
            }
            if (j > i && (j - i) >= 8u) {
                const char* token = line + i;
                size_t      token_len = j - i;
                if (token_has_library_suffix(token, token_len)) {
                    emit_colored_span(stderr, FLOW_CLR_GREEN, line, i, token_len);
                    i = j;
                    continue;
                }
            }
        }

        fputc(line[i], stderr);
        i++;
    }
}

void print_trace(const char* fmt, ...) {
    va_list args;
    char    line[4096];
    int     n;
    int     has_ansi;

    if (!g_trace_enabled) {
        return;
    }

    va_start(args, fmt);
    n = vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);

    if (n < 0) {
        return;
    }

    has_ansi = (strchr(line, '\x1b') != NULL);

    if (flow_is_color_enabled() && !has_ansi) {
        emit_trace_with_semantic_colors(line);
        return;
    }

    fputs(line, stderr);
}
