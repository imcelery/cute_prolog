#include "native_runtime.h"

#include "raylib.h"
#include "rlgl.h"

#include <cmath>

namespace native {
struct GraphicsSession {
    using Args = std::span<const Word>;
    bool window = false;
    bool frame = false;
    bool camera = false;
    int next_texture = 1;
    std::unordered_map<int, Texture2D> textures;

    ~GraphicsSession() { close(); }
    void close() {
        if (!window) return;
        if (camera) EndMode3D();
        if (frame) EndDrawing();
        for (const auto& entry : textures) UnloadTexture(entry.second);
        textures.clear();
        CloseWindow();
        window = frame = camera = false;
    }

    static int integer_arg(Context& rt, Word arg, int low, int high) {
        arg = rt.root(arg);
        if (variable(arg)) throw RuntimeFault(Fault::instantiation);
        if (!is_integer(arg)) rt.predicate_error("type_error", "integer", arg);
        const auto n = integer(arg);
        if (n < low || n > high) rt.predicate_error("domain_error", "graphics_integer", arg);
        return n;
    }
    static float number_arg(Context& rt, Word arg) {
        arg = rt.root(arg);
        if (variable(arg)) throw RuntimeFault(Fault::instantiation);
        if (!is_integer(arg) && !is_float(arg)) rt.predicate_error("type_error", "number", arg);
        const auto n = rt.numeric_value(arg);
        if (!std::isfinite(n) || std::abs(n) > 1e7) rt.predicate_error("domain_error", "graphics_number", arg);
        return static_cast<float>(n);
    }
    static Vector3 vector_arg(Context& rt, Args args) {
        return {number_arg(rt, args[0]), number_arg(rt, args[1]), number_arg(rt, args[2])};
    }
    static Color color_arg(Context& rt, Args args) {
        return {static_cast<unsigned char>(integer_arg(rt, args[0], 0, 255)),
                static_cast<unsigned char>(integer_arg(rt, args[1], 0, 255)),
                static_cast<unsigned char>(integer_arg(rt, args[2], 0, 255)), 255};
    }
    static void state(Context& rt, bool valid, std::string_view required) {
        if (!valid) rt.predicate_error("domain_error", "graphics_state", rt.intern_atom(required));
    }
    auto texture(Context& rt, Word arg) {
        const auto found = textures.find(integer_arg(rt, arg, 1, std::numeric_limits<int>::max()));
        if (found == textures.end()) rt.predicate_error("existence_error", "texture", rt.root(arg));
        return found;
    }

    bool open_window(Context& rt, Args a) {
        state(rt, !window, "closed_window");
        const int width = integer_arg(rt, a[0], 1, 16384);
        const int height = integer_arg(rt, a[1], 1, 16384);
        const std::string title(rt.require_atom(a[2]));
        InitWindow(width, height, title.c_str());
        window = IsWindowReady();
        if (!window) rt.predicate_error("resource_error", "graphics_window");
        SetTargetFPS(60);
        return true;
    }
    bool close_window(Context&, Args) { close(); return true; }
    bool should_close(Context& rt, Args) {
        state(rt, window && !frame, "between_frames");
        return WindowShouldClose();
    }
    bool elapsed(Context& rt, Args a) {
        state(rt, window, "open_window");
        return rt.unify(a[0], rt.float_word(GetTime()));
    }
    bool begin_frame(Context& rt, Args a) {
        state(rt, window && !frame, "between_frames");
        const auto color = color_arg(rt, a);
        BeginDrawing();
        frame = true;
        ClearBackground(color);
        return true;
    }
    bool end_frame(Context& rt, Args) {
        state(rt, frame && !camera, "frame_2d");
        EndDrawing();
        frame = false;
        return true;
    }
    bool begin_3d(Context& rt, Args a) {
        state(rt, frame && !camera, "frame_2d");
        const auto eye = vector_arg(rt, a);
        const auto target = vector_arg(rt, a.subspan(3));
        if (eye.x == target.x && eye.z == target.z)
            rt.predicate_error("domain_error", "graphics_camera_direction");
        BeginMode3D({eye, target, {0, 1, 0}, 45.0f, CAMERA_PERSPECTIVE});
        camera = true;
        return true;
    }
    bool end_3d(Context& rt, Args) {
        state(rt, camera, "frame_3d");
        EndMode3D();
        camera = false;
        return true;
    }
    bool cube(Context& rt, Args a) {
        state(rt, camera, "frame_3d");
        const auto position = vector_arg(rt, a);
        const auto size = number_arg(rt, a[3]);
        if (size <= 0) rt.predicate_error("domain_error", "positive_size", rt.root(a[3]));
        const auto color = color_arg(rt, a.subspan(4));
        DrawCube(position, size, size, size, color);
        DrawCubeWires(position, size, size, size, BLACK);
        return true;
    }
    bool grid(Context& rt, Args a) {
        state(rt, camera, "frame_3d");
        const auto slices = integer_arg(rt, a[0], 1, 512);
        const auto spacing = number_arg(rt, a[1]);
        if (spacing <= 0) rt.predicate_error("domain_error", "positive_size", rt.root(a[1]));
        DrawGrid(slices, spacing);
        return true;
    }
    bool load_texture(Context& rt, Args a) {
        state(rt, window && !frame, "between_frames");
        if (!variable(rt.root(a[1]))) rt.predicate_error("type_error", "variable", rt.root(a[1]));
        if (next_texture == std::numeric_limits<int>::max()) rt.predicate_error("resource_error", "texture_handles");
        const std::string file(rt.require_atom(a[0]));
        const auto image = LoadTexture(file.c_str());
        if (image.id == 0) rt.predicate_error("existence_error", "image", rt.root(a[0]));
        const int id = next_texture++;
        try { textures.emplace(id, image); } catch (...) { UnloadTexture(image); throw; }
        return rt.unify(a[1], integer_word(id));
    }
    bool draw_texture(Context& rt, Args a) {
        state(rt, frame && !camera, "frame_2d");
        const auto image = texture(rt, a[0])->second;
        const auto x = integer_arg(rt, a[1], -100000, 100000);
        const auto y = integer_arg(rt, a[2], -100000, 100000);
        DrawTexture(image, x, y, WHITE);
        return true;
    }
    bool unload_texture(Context& rt, Args a) {
        state(rt, window && !frame, "between_frames");
        const auto found = texture(rt, a[0]);
        UnloadTexture(found->second);
        textures.erase(found);
        return true;
    }
    bool screenshot(Context& rt, Args a) {
        state(rt, frame && !camera, "frame_2d");
        const std::string file(rt.require_atom(a[0]));
        rlDrawRenderBatchActive();
        const auto image = LoadImageFromScreen();
        const bool saved = image.data && ExportImage(image, file.c_str());
        if (image.data) UnloadImage(image);
        if (!saved) rt.permission_error("output", "source_sink", rt.root(a[0]));
        return true;
    }
};

void register_graphics(Context& rt) {
    rt.graphics_ = std::make_shared<GraphicsSession>();
    const auto module = static_cast<Symbol>(rt.intern_atom("cute_graphics") >> 2);
    const auto bind = [&]<auto method>(std::string_view name, unsigned arity) {
        const auto key = predicate_key(static_cast<Symbol>(rt.intern_atom(name) >> 2), arity);
        const auto target = predicate_key(static_cast<Symbol>(rt.intern_atom("$cute_graphics:" + std::string(name)) >> 2), arity);
        rt.module_targets[module].emplace(key, target);
        rt.module_exports[module].push_back(key);
        rt.predicates.emplace(target, [](Context& context, std::span<const Word> args, Continuation next) {
            return ((*context.graphics_).*method)(context, args) && next();
        });
    };
    bind.operator()<&GraphicsSession::open_window>("open_window", 3);
    bind.operator()<&GraphicsSession::close_window>("close_window", 0);
    bind.operator()<&GraphicsSession::should_close>("should_close", 0);
    bind.operator()<&GraphicsSession::elapsed>("elapsed", 1);
    bind.operator()<&GraphicsSession::begin_frame>("begin_frame", 3);
    bind.operator()<&GraphicsSession::end_frame>("end_frame", 0);
    bind.operator()<&GraphicsSession::begin_3d>("begin_3d", 6);
    bind.operator()<&GraphicsSession::end_3d>("end_3d", 0);
    bind.operator()<&GraphicsSession::cube>("cube", 7);
    bind.operator()<&GraphicsSession::grid>("grid", 2);
    bind.operator()<&GraphicsSession::load_texture>("load_texture", 2);
    bind.operator()<&GraphicsSession::draw_texture>("draw_texture", 3);
    bind.operator()<&GraphicsSession::unload_texture>("unload_texture", 1);
    bind.operator()<&GraphicsSession::screenshot>("screenshot", 1);
}
}
