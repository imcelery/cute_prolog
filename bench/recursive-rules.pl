recursive_case(graph, X) :- route(999, X).
recursive_case(reverse, X) :- input(List), rev(List, nil, Reversed), first(Reversed, X).
recursive_case(pick, X) :- input(List), pick(List, X), accept(X).
recursive_case(reverse_full, X) :- input(List), rev(List, nil, Reversed), pick(Reversed, X).

% Deliberately bind the second argument of edge/2.
route(To, From) :- edge(From, To).
route(To, From) :- edge(Middle, To), route(Middle, From).

rev(nil, Acc, Acc).
rev(cell(X, Xs), Acc, Result) :- rev(Xs, cell(X, Acc), Result).
first(cell(X, _), X).

pick(cell(X, _), X).
pick(cell(_, Xs), X) :- pick(Xs, X).
accept(3).
accept(7).
accept(11).
