:- include('native-holdout.pl').

holdout_main :-
    ( holdout_case(Case),
      findall(X, example(Case, X), Answers),
      write(Case),
      holdout_print(Answers), nl,
      fail
    ; true
    ).

holdout_case(walk).
holdout_case(splits).
holdout_case(first).
holdout_case(shared).
holdout_case(rollback).
holdout_case(empty).
holdout_case(if_rewind).
holdout_case(if_commit).
holdout_case(exception_past_cut).
holdout_case(exception_condition).

holdout_print([]).
holdout_print([X|Xs]) :-
    write(','), write(X),
    holdout_print(Xs).
