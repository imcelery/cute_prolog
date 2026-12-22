#pragma once

inline constexpr auto native_lists = R"(
:- module(native_lists, [member/2, memberchk/2, append/3, length/2, reverse/2, select/3, last/2]).

member(X, [X|_]).
member(X, [_|Xs]) :- member(X, Xs).
memberchk(X, Xs) :- member(X, Xs), !.

append([], Ys, Ys).
append([X|Xs], Ys, [X|Zs]) :- append(Xs, Ys, Zs).

length(List, N) :- integer(N), !, length_n(List, N).
length(List, N) :- var(N), length_from(List, 0, N).
length_n([], 0).
length_n([_|Xs], N) :- N > 0, Next is N - 1, length_n(Xs, Next).
length_from([], N, N).
length_from([_|Xs], A, N) :- Next is A + 1, length_from(Xs, Next, N).

reverse(Xs, Ys) :- reverse_bound(Xs, [], Ys, Ys).
reverse_bound([], Acc, Acc, []).
reverse_bound([X|Xs], Acc, Ys, [_|Bound]) :- reverse_bound(Xs, [X|Acc], Ys, Bound).

select(X, [X|Xs], Xs).
select(X, [Y|Ys], [Y|Zs]) :- select(X, Ys, Zs).

last([X], X).
last([_|Xs], X) :- last(Xs, X).
)";
