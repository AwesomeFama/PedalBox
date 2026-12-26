// The part of the CLAP 1.2 plugin interface that this plugin uses, written out by hand so nothing needs downloading.
// CLAP is by Alexandre Bique and others, MIT licence: https://github.com/free-audio/clap
#pragma once
#include <cstdint>

extern "C" {
struct clap_version { uint32_t major, minor, revision; };
struct clap_host {
    clap_version version; void* host_data; const char *name, *vendor, *url, *release;
    const void* (*get_extension)(const clap_host*, const char*); void (*request_restart)(const clap_host*); void (*request_process)(const clap_host*); void (*request_callback)(const clap_host*);
};
struct clap_plugin_descriptor { clap_version version; const char *id, *name, *vendor, *url, *manual_url, *support_url, *release, *description; const char* const* features; };

struct clap_event_header { uint32_t size, time; uint16_t space_id, type; uint32_t flags; };
enum { CLAP_EVENT_PARAM_VALUE = 5, CLAP_EVENT_PARAM_GESTURE_BEGIN = 7, CLAP_EVENT_PARAM_GESTURE_END = 8 };
struct clap_event_param_value { clap_event_header header; uint32_t param_id; void* cookie; int32_t note_id; int16_t port_index, channel, key; double value; };
struct clap_event_param_gesture { clap_event_header header; uint32_t param_id; };
struct clap_input_events { void* ctx; uint32_t (*size)(const clap_input_events*); const clap_event_header* (*get)(const clap_input_events*, uint32_t); };
struct clap_output_events { void* ctx; bool (*try_push)(const clap_output_events*, const clap_event_header*); };

struct clap_audio_buffer { float** data32; double** data64; uint32_t channel_count, latency; uint64_t constant_mask; };
struct clap_process {
    int64_t steady_time; uint32_t frames_count; const void* transport; const clap_audio_buffer* audio_inputs; clap_audio_buffer* audio_outputs;
    uint32_t audio_inputs_count, audio_outputs_count; const clap_input_events* in_events; const clap_output_events* out_events;
};
enum { CLAP_PROCESS_ERROR = 0, CLAP_PROCESS_CONTINUE = 1 };

struct clap_plugin {
    const clap_plugin_descriptor* desc; void* plugin_data;
    bool (*init)(const clap_plugin*); void (*destroy)(const clap_plugin*); bool (*activate)(const clap_plugin*, double, uint32_t, uint32_t); void (*deactivate)(const clap_plugin*);
    bool (*start_processing)(const clap_plugin*); void (*stop_processing)(const clap_plugin*); void (*reset)(const clap_plugin*); int32_t (*process)(const clap_plugin*, const clap_process*);
    const void* (*get_extension)(const clap_plugin*, const char*); void (*on_main_thread)(const clap_plugin*);
};
struct clap_plugin_factory { uint32_t (*get_plugin_count)(const clap_plugin_factory*); const clap_plugin_descriptor* (*get_plugin_descriptor)(const clap_plugin_factory*, uint32_t); const clap_plugin* (*create_plugin)(const clap_plugin_factory*, const clap_host*, const char*); };
struct clap_plugin_entry { clap_version version; bool (*init)(const char*); void (*deinit)(); const void* (*get_factory)(const char*); };

struct clap_audio_port_info { uint32_t id; char name[256]; uint32_t flags, channel_count; const char* port_type; uint32_t in_place_pair; };
struct clap_plugin_audio_ports { uint32_t (*count)(const clap_plugin*, bool); bool (*get)(const clap_plugin*, uint32_t, bool, clap_audio_port_info*); };

enum { CLAP_PARAM_IS_STEPPED = 1, CLAP_PARAM_IS_HIDDEN = 4, CLAP_PARAM_IS_BYPASS = 16, CLAP_PARAM_IS_AUTOMATABLE = 32 };
enum { CLAP_PARAM_RESCAN_VALUES = 1, CLAP_PARAM_RESCAN_TEXT = 2, CLAP_PARAM_RESCAN_INFO = 4 };
struct clap_param_info { uint32_t id, flags; void* cookie; char name[256], module[1024]; double min_value, max_value, default_value; };
struct clap_plugin_params {
    uint32_t (*count)(const clap_plugin*); bool (*get_info)(const clap_plugin*, uint32_t, clap_param_info*); bool (*get_value)(const clap_plugin*, uint32_t, double*);
    bool (*value_to_text)(const clap_plugin*, uint32_t, double, char*, uint32_t); bool (*text_to_value)(const clap_plugin*, uint32_t, const char*, double*);
    void (*flush)(const clap_plugin*, const clap_input_events*, const clap_output_events*);
};
struct clap_host_params { void (*rescan)(const clap_host*, uint32_t); void (*clear)(const clap_host*, uint32_t, uint32_t); void (*request_flush)(const clap_host*); };

struct clap_istream { void* ctx; int64_t (*read)(const clap_istream*, void*, uint64_t); };
struct clap_ostream { void* ctx; int64_t (*write)(const clap_ostream*, const void*, uint64_t); };
struct clap_plugin_state { bool (*save)(const clap_plugin*, const clap_ostream*); bool (*load)(const clap_plugin*, const clap_istream*); };
struct clap_host_state { void (*mark_dirty)(const clap_host*); };
struct clap_plugin_render { bool (*has_hard_realtime_requirement)(const clap_plugin*); bool (*set)(const clap_plugin*, int32_t); };   // 0: as it plays, 1: offline
struct clap_plugin_latency { uint32_t (*get)(const clap_plugin*); };
struct clap_host_latency { void (*changed)(const clap_host*); };

struct clap_window { const char* api; void* handle; };
struct clap_gui_resize_hints { bool can_resize_horizontally, can_resize_vertically, preserve_aspect_ratio; uint32_t aspect_ratio_width, aspect_ratio_height; };
struct clap_plugin_gui {
    bool (*is_api_supported)(const clap_plugin*, const char*, bool); bool (*get_preferred_api)(const clap_plugin*, const char**, bool*); bool (*create)(const clap_plugin*, const char*, bool); void (*destroy)(const clap_plugin*);
    bool (*set_scale)(const clap_plugin*, double); bool (*get_size)(const clap_plugin*, uint32_t*, uint32_t*); bool (*can_resize)(const clap_plugin*); bool (*get_resize_hints)(const clap_plugin*, clap_gui_resize_hints*);
    bool (*adjust_size)(const clap_plugin*, uint32_t*, uint32_t*); bool (*set_size)(const clap_plugin*, uint32_t, uint32_t); bool (*set_parent)(const clap_plugin*, const clap_window*); bool (*set_transient)(const clap_plugin*, const clap_window*);
    void (*suggest_title)(const clap_plugin*, const char*); bool (*show)(const clap_plugin*); bool (*hide)(const clap_plugin*);
};
struct clap_host_gui { void (*resize_hints_changed)(const clap_host*); bool (*request_resize)(const clap_host*, uint32_t, uint32_t); bool (*request_show)(const clap_host*); bool (*request_hide)(const clap_host*); void (*closed)(const clap_host*, bool); };

enum { CLAP_POSIX_FD_READ = 1 << 0, CLAP_POSIX_FD_WRITE = 1 << 1, CLAP_POSIX_FD_ERROR = 1 << 2 };
struct clap_plugin_posix_fd_support { void (*on_fd)(const clap_plugin*, int, uint32_t); };
struct clap_host_posix_fd_support { bool (*register_fd)(const clap_host*, int, uint32_t); bool (*modify_fd)(const clap_host*, int, uint32_t); bool (*unregister_fd)(const clap_host*, int); };

struct clap_plugin_timer_support { void (*on_timer)(const clap_plugin*, uint32_t); };
struct clap_host_timer_support { bool (*register_timer)(const clap_host*, uint32_t, uint32_t*); bool (*unregister_timer)(const clap_host*, uint32_t); };
}
