:- module(native_import_fixture, [runtime_value/1]).
:- use_module('native-import-dependency.pl', [dependency_value/1, unit//1]).

runtime_value(X) :- dependency_value(N), phrase(unit(M), [2]), X is N + M.
