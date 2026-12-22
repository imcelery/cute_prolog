app_session :-
    write(cute_ready), nl, flush_output,
    read(Program), load_application(Program),
    read(Data), consult(Data),
    write(cute_loaded), nl, flush_output,
    read(run(Application, Repeats)),
    run_application(Repeats, Application, 0, Total),
    write(cute_answer), write(','), write(Total), nl, flush_output,
    halt.

load_application(precompiled) :- !.
load_application(File) :- consult(File).

application(routes, Count) :- routes_workload(Count).
application(access, Count) :- audit_workload(Count).

run_application(0, _, Total, Total) :- !.
run_application(Repeats, Application, SoFar, Total) :-
    application(Application, Count),
    Next is SoFar + Count,
    Remaining is Repeats - 1,
    run_application(Remaining, Application, Next, Total).
