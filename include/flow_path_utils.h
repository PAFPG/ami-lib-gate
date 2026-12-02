#ifndef FLOW_PATH_UTILS_H
#define FLOW_PATH_UTILS_H

#include <stddef.h>

typedef int (*flow_wildcard_match_cb_t)(const char* full_path, void* user_ctx);

int         flow_has_wildcards(const char* path);
const char* flow_path_basename_ptr(const char* path);
void        flow_path_dir_prefix(const char* path, char* out, size_t out_size);
int         flow_expand_wildcard_matches(const char*              pattern,
                                         flow_wildcard_match_cb_t callback,
                                         void* user_ctx, int* out_match_count);
int         flow_expand_wildcard_matches_ex(const char*              pattern,
                                            flow_wildcard_match_cb_t callback,
                                            void* user_ctx, int* out_match_count,
                                            int recursive);
int         flow_count_wildcard_matches_ex(const char* pattern, int* out_match_count,
                                           int recursive);
int         flow_prepare_input_pattern(const char* input_path, char* out_pattern,
                                       size_t out_pattern_size, int* out_is_wildcard);

int  mkdir_if_needed_host(const char* path);
int  ensure_directory_recursive_host(const char* path);
int  ensure_parent_directories_host(const char* file_path);
void flow_resolve_exe_host_path(const char* input_path, char* out,
                                size_t out_size);
int  flow_set_amiga_root_host(const char* path);
int  flow_should_use_020_library_root(void);
int  flow_build_020_library_path(const char* logical_path, char* out,
                                 size_t out_size);
void flow_amiga_to_host_path(const char* amiga_path, char* out,
                             size_t out_size);
void flow_format_host_path_relative(const char* host_path, char* out,
                                    size_t out_size);
int  flow_read_host_file(const char* path, unsigned char** out_buf,
                         size_t* out_size);
int  flow_read_host_file_prefix(const char* path, unsigned char* out_buf,
                                size_t out_capacity, size_t* out_size);
int  flow_path_ends_with_decrunched(const char* path);
int  flow_resolve_default_output_path(const char* default_name, char* out,
                                      size_t out_size);
int  flow_resolve_default_output_path_from_input(const char* input_path,
                                                 const char* suffix,
                                                 int         insert_before_extension,
                                                 char* out, size_t out_size);
int  flow_build_retagged_path(const char* input_path, char tag_kind,
                              const char* const* tags, size_t tag_count,
                              char* out_path, size_t out_path_size,
                              char* out_err, size_t out_err_size);
int  flow_retag_scanned_file(const char* input_path, char tag_kind,
                             const char* const* tags, size_t tag_count,
                             char* out_path, size_t out_path_size, char* out_err,
                             size_t out_err_size);
void sanitize_relative_archive_path(const char* input, char* out,
                                    size_t out_size);
void normalize_archive_entry_lookup_path(const char* input, char* out,
                                         size_t out_size);

#endif
