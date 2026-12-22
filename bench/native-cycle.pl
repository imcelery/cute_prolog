cycle_case(check, 1) :- =(X, f(X)), =(Y, f(Y)), =(X, Y).
cycle_case(check, 2) :- =(X, f(X)), =(Y, f(g(Y))), =(X, Y).
cycle_case(check, 3) :-
    cycle_prefix(128, X, Xs), X = Xs,
    cycle_prefix(128, Y, Ys), Y = Ys, X = Y.
cycle_case(check, 4) :-
    cycle_prefix(128, f(X), Xs), X = Xs,
    cycle_prefix(128, g(Y), Ys), Y = Ys, X = Y.

cycle_prefix(0, Tail, Tail).
cycle_prefix(N, Tail, [a|Rest]) :-
    N > 0, Next is N - 1, cycle_prefix(Next, Tail, Rest).
