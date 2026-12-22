:- include('recursive-rules.pl').
:- include('out/recursive-data.pl').
:- include('general-rules.pl').
:- include('query-timing.pl').

recursive_spec(graph, 120).
recursive_spec(reverse, 2000).
recursive_spec(pick, 1500).
recursive_spec(reverse_full, 2000).

general_spec(unify, 3000).
general_spec(rollback, 1500).
general_spec(join, 500).

recursive_main(Clock) :-
    recursive_main(Clock, standard).

recursive_main(Clock, Mode) :-
    ( workload(Mode, Name, Iterations, Goal, X),
      findall(X, Goal, Answers),
      write(answers), write(','), write(Name),
      print_answers(Answers), nl,
      recursive_samples(Clock, Name, Iterations, 1, Goal, X),
      fail
    ; true
    ).

workload(_, Name, N, recursive_case(Name, X), X) :- recursive_spec(Name, N).
workload(general, Name, N, general_case(Name, X), X) :- general_spec(Name, N).
