:- use_module(library(cute_graphics)).

check :-
    catch(end_frame, error(domain_error(graphics_state,frame_2d),_), Caught = yes),
    Caught == yes,
    open_window(128, 128, 'CUTE graphics smoke test'),
    begin_frame(18, 24, 35),
    begin_3d(4, 3, 4, 0, 0, 0),
    cube(0, 0, 0, 1, 0, 200, 200),
    grid(8, 1),
    end_3d,
    screenshot('graphics-smoke.png'),
    end_frame,
    load_texture('graphics-smoke.png', Texture),
    begin_frame(0, 0, 0),
    draw_texture(Texture, 0, 0),
    end_frame,
    unload_texture(Texture),
    close_window.
