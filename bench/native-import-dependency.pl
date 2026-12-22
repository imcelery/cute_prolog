:- module(native_import_dependency, [dependency_value/1, unit//1]).

dependency_value(7).
unit(X) --> [X].
private_dependency(11).
