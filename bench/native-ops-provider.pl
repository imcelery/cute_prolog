:- module(native_ops_provider, [op(450, xfy, joins_with), op(500, yfx, extra_join), next_value/1, other_value/1]).
:- dynamic(seed_value/1).
:- initialization(assertz(seed_value(7))).

next_value(Value) :- seed_value(Seed), Value is Seed + 1.
other_value(40).
