general_case(unify, X) :-
    unify_left(Left),
    unify_right(Right),
    =(packet(Left, Left, X), packet(Right, Right, 17)).

general_case(rollback, X) :-
    input(List),
    pick(List, Value),
    =(pair(X, X), pair(Value, 7)).

general_case(join, X) :-
    edge(Middle, 999),
    edge(X, Middle),
    edge(Y, X),
    edge(Y, X).
