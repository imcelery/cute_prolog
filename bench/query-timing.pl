print_answers([]).
print_answers([X|Xs]) :-
    write(','), write(X),
    print_answers(Xs).

recursive_samples(_, _, _, 8, _, _) :- !.
recursive_samples(Clock, Name, N, Sample, Goal, X) :-
    statistics(Clock, [Start|_]),
    run_queries(Goal, X, N, 0, Check),
    statistics(Clock, [Stop|_]),
    Milliseconds is Stop - Start,
    write(result), write(','), write(Name), write(','),
    write(Sample), write(','), write(N), write(','),
    write(Milliseconds), write(','), write(Check), nl,
    Next is Sample + 1,
    recursive_samples(Clock, Name, N, Next, Goal, X).

run_queries(_, _, 0, Check, Check) :- !.
run_queries(Goal, X, N, Acc, Check) :-
    findall(X, Goal, Answers),
    fingerprint(Answers, Acc, NextAcc),
    Next is N - 1,
    run_queries(Goal, X, Next, NextAcc, Check).

fingerprint([], Acc, Acc).
fingerprint([X|Xs], Acc, Check) :-
    Next is (Acc * 33 + X + 1) mod 1000003,
    fingerprint(Xs, Next, Check).
