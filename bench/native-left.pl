:- module(left_scores, [score/2, meta_score/1, remember/1, stored/1, token//1]).
:- dynamic(cache/1).

score(N, X) :- loop(N, 0, X).
loop(0, V, X) :- secret(V, X).
loop(N, V, X) :- N > 0, M is N - 1, W is V + 1, loop(M, W, X).
secret(V, X) :- X is V + 2.
meta_score(X) :- Goal = secret(5, X), call(Goal).
remember(X) :- retractall(cache(_)), assertz(cache(X)).
stored(X) :- cache(X).
token(X) --> [X].
