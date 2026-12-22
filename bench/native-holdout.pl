example(walk, X) :- routes(1, X).
example(splits, X) :- sample_data(List), concatenate(_, [X|_], List).
example(first, X) :- sample_data(List), flip(List, [], [X|_]).
example(shared, X) :- =(pack(Y, Y), pack(tag(X), tag(-9))).
example(rollback, X) :- sample_data(List), item(List, X), =(pair(Y, Y), pair(X, 2)).
example(empty, X) :- sample_data(List), item(List, X), fail.
example(if_rewind, X) :- (A = 1, A = 2 -> X = 99; A = 7, X = A).
example(if_commit, X) :- (1 = 1 -> X = 2, X = 3; X = 8).
example(exception_past_cut, X) :- catch(raise_before_cut, tag(X), true).
example(exception_condition, X) :-
    catch((throw(tag(13)) -> X = 99; X = 98), tag(X), true).

raise_before_cut :- throw(tag(12)), !.

sample_data([-3,2,9,2,7]).

link(1, 2).
link(1, 3).
link(2, 4).
link(2, 4).
link(3, 5).
link(5, 6).
routes(Node, X) :- link(Node, X).
routes(Node, X) :- link(Node, Via), routes(Via, X).

concatenate([], Tail, Tail).
concatenate([Head|Rest], Tail, [Head|Result]) :- concatenate(Rest, Tail, Result).
flip([], Result, Result).
flip([Head|Rest], Acc, Result) :- flip(Rest, [Head|Acc], Result).
item([X|_], X).
item([_|Rest], X) :- item(Rest, X).
