:- use_module(library(cute_graphics)).

start :-
    open_window(960, 540, 'CUTE Prolog 3D'),
    catch(loop, Error, (close_window, throw(Error))),
    close_window.

loop :-
    repeat,
    (should_close -> ! ; frame, fail).

frame :-
    elapsed(T),
    X is 6.0 * cos(T * 0.6),
    Z is 6.0 * sin(T * 0.6),
    begin_frame(18, 24, 35),
    begin_3d(X, 4, Z, 0, 0.6, 0),
    grid(16, 1),
    cube(0, 0.65, 0, 1.3, 32, 180, 214),
    cube(2, 0.4, 0, 0.8, 241, 130, 43),
    end_3d,
    end_frame.
