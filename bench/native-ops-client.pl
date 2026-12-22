:- module(native_ops_client, [client_value/1]).
:- reexport('native-ops-bridge.pl').

client_expression(d joins_with e).
client_value(Value) :- client_expression(joins_with(d,e)), bridge_value(N), Value is N + 1.
