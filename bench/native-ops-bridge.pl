:- module(native_ops_bridge, [bridge_value/1]).
:- reexport('native-ops-provider.pl', [op(450, xfy, joins_with), next_value/1]).
:- dynamic(bridge_value/1).
:- initialization(setup_bridge, after_load).

bridge_expression(a joins_with b joins_with c).
setup_bridge :- bridge_expression(joins_with(a, joins_with(b,c))), next_value(N), X is N + 1, assertz(bridge_value(X)).
