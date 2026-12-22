:- include('out/facts.pl').

% Each goal returns a check value and succeeds once.
work(index_first, N, Check) :- lookup(first, N, 0, Check).
work(index_second, N, Check) :- lookup(second, N, 0, Check).
work(index_missing, N, Check) :- lookup(missing, N, 0, Check).
work(arithmetic, N, Check) :- arithmetic(N, 0, Check).
work(unify, N, Check) :- unify_loop(N, pair(node(7, 11), node(13, 17)), 0, Check).
work(unify_control, N, Check) :- unify_control(N, value(7), 0, Check).
work(backtrack, N, done) :-
    (answer(N, _), fail ; true).

lookup(_, 0, Check, Check) :- !.
lookup(Mode, N, Acc, Check) :-
    Key is 1 + (N mod 1024),
    find_value(Mode, Key, Value),
    NextAcc is Acc + Value,
    Next is N - 1,
    lookup(Mode, Next, NextAcc, Check).

find_value(first, Key, Value) :- first_key(Key, Value), !.
find_value(second, Key, Value) :- second_key(Value, Key), !.
find_value(missing, Key, 0) :-
    Missing is Key + 1024,
    \+ first_key(Missing, _).

arithmetic(0, Check, Check) :- !.
arithmetic(N, Acc, Check) :-
    NextAcc is (Acc * 33 + N) mod 65521,
    Next is N - 1,
    arithmetic(Next, NextAcc, Check).

unify_loop(0, _, Check, Check) :- !.
unify_loop(N, Term, Acc, Check) :-
    unpack(Term, X),
    NextAcc is Acc + X,
    Next is N - 1,
    unify_loop(Next, Term, NextAcc, Check).

unpack(pair(node(X, 11), node(13, 17)), X).
unpack_value(value(X), X).

unify_control(0, _, Check, Check) :- !.
unify_control(N, Term, Acc, Check) :-
    unpack_value(Term, X),
    NextAcc is Acc + X,
    Next is N - 1,
    unify_control(Next, Term, NextAcc, Check).

answer(N, N) :- N > 0.
answer(N, X) :-
    N > 1,
    Next is N - 1,
    answer(Next, X).

spec(index_first, 500000).
spec(index_second, 50000).
spec(index_missing, 500000).
spec(arithmetic, 5000000).
spec(unify, 5000000).
spec(unify_control, 5000000).
spec(backtrack, 5000000).

main(Clock) :-
    findall(X, answer(4, X), [4, 3, 2, 1]),
    (spec(Name, N), samples(Clock, Name, N, 1), fail ; true).

samples(_, _, _, 8) :- !.
samples(Clock, Name, N, Sample) :-
    statistics(Clock, [Start|_]),
    work(Name, N, Check),
    statistics(Clock, [End|_]),
    Elapsed is End - Start,
    write(result), write(','), write(Name), write(','),
    write(Sample), write(','), write(N), write(','),
    write(Elapsed), write(','), write(Check), nl,
    Next is Sample + 1,
    samples(Clock, Name, N, Next).
