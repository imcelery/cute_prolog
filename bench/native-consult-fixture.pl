:- op(500, xfy, connects).
:- dynamic(loaded_link/2).

loaded_link(a connects b connects c, 7).
loaded_score(X) :- loaded_link(connects(a,connects(b,c)), N), X is N + 1.
