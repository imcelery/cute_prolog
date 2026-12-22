:- use_module('native-left.pl', [score/2, token//1]).
:- use_module('native-right.pl', []).
:- use_module(library(lists), [reverse/2, select/3, member/2, append/3, last/2]).
:- set_prolog_flag(double_quotes, codes).
:- dynamic(iso_init_state/1).
:- initialization(assertz(iso_init_state(5))).
:- initialization((iso_init_state(Prev), (Chosen = 1; Chosen = 9), Next is Prev + Chosen, assertz(iso_init_state(Next)))).
:- char_conversion(z, y).
:- set_prolog_flag(char_conversion, on).
iso_static_conversion(zulu, 'zulu').
:- set_prolog_flag(char_conversion, off).
:- char_conversion(z, z).
:- op(500, yfx, joins).
:- op(600, xfy, chains).
:- op(350, fy, badge).
:- op(300, yf, done).

surface_case(modules, X) :- score(36, A), right_scores:score(36, B), X is A * 100 + B.
surface_case(lists, X) :-
    reverse([1,2,3,4,5,6,2,8,9,10,11,12], R),
    select(2, R, S), length(S, N), last(S, End), X is N * 10 + End.
surface_case(splits, X) :- append(_, [X|_], [3,1,3,7,5]).
surface_case(codes, X) :- get_code(X).
surface_case(terms, X) :- read(packet(X, [1,2])).
surface_case(write_terms, X) :- write(packet([1,2],a)), nl, X = 7.
surface_case(grammar, X) :- phrase(sum_tokens(0, X), [1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16]).
surface_case(meta_more, X) :- make_meta(Closure), call(Closure, 3, 4, X).
surface_case(file_stream, X) :- file_roundtrip('out/surface-stream-benchmark.pl', X).
surface_case(collection, X) :- findall(Y, member(Y, [4,2,4,8]), [A,B,C,D]), X is A + B + C + D.
surface_case(iso_float, X) :- float_steps(24, 0.25, R), X is round(R * 2.0).
surface_case(iso_terms, X) :- functor(Term, packet, 2), arg(2, Term, 7), Term =.. [packet, 4, B], X is 4 + B.
surface_case(iso_sets, X) :- setof(Y, Key^iso_pair(Key, Y), Set), Set = [A,B,C], X is A * 100 + B * 10 + C.
surface_case(iso_atoms, X) :-
    atom_concat(prolog, runtime, Term), sub_atom(Term, 6, 3, 4, Part), atom_length(Part, X).
surface_case(iso_stream_options, X) :- iso_binary_stream(X).

float_steps(0, Acc, Acc).
float_steps(N, Acc, X) :- N > 0, M is N - 1, Next is (Acc + 0.75) * 1.0, float_steps(M, Next, X).

iso_pair(2, 8).
iso_pair(1, 4).
iso_pair(2, 3).
iso_pair(1, 4).
iso_pair(1, 8).
iso_pair(2, 8).

iso_float_key(1.0, 7).
iso_float_key(2.0, 8).
iso_float_key(3.0, 9).
iso_float_key(4.0, 10).
iso_float_key(5.0, 11).

sum_tokens(Acc, Acc) --> [].
sum_tokens(Acc, Sum) --> [X], {Next is Acc + X}, sum_tokens(Next, Sum).
choice_token(X) --> ([X]; [0,X]).
grammar_condition(X) --> ([1] -> [X]; [X]).
grammar_cut(X) --> ([1], !, [X]; [Y,_], {X is Y + 10}).
grammar_guard(X) --> \+ [0], [X].
make_meta(closure(2)).
closure(A, B, C, X) :- X is A * 100 + B * 10 + C.

surface_check(module_names, X) :- score(2, A), right_scores:score(2, B), X is A * 10 + B.
surface_check(module_meta, X) :- left_scores:meta_score(X).
surface_check(qualified_meta, X) :- Goal = right_scores:score(3, X), call(Goal).
surface_check(module_dynamic, X) :-
    left_scores:remember(8), right_scores:remember(9),
    left_scores:stored(A), right_scores:stored(B), X is A * 10 + B.
surface_check(member_order, X) :- member(X, [3,1,3]).
surface_check(memberchk_first, X) :- memberchk(X, [3,1,3]).
surface_check(reverse_input, X) :- reverse(A, [3,2,1]), member(X, A).
surface_check(length_build, X) :- length(A, 2), A = [7,X], X = 8.
surface_check(select_order, X) :- select(2, [1,2,3,2], [1,X,_]).
surface_check(call_more, X) :- make_meta(Closure), call(Closure, 3, 4, X).
surface_check(qualified_more, X) :- Goal = right_scores:score, call(Goal, 3, X).
surface_check(grammar_prefix, X) :- phrase((token(X), [9]), [7,9,10], [10]).
surface_check(grammar_choice, X) :- phrase(choice_token(X), [0,7], _).
surface_check(grammar_generate, X) :- phrase(token(9), List), member(X, List).
surface_check(grammar_condition, X) :- phrase(grammar_condition(X), [1,8,7], [7]).
surface_check(grammar_cut, X) :- phrase(grammar_cut(X), [1,8], []).
surface_check(grammar_variable, X) :- Grammar = token(X), phrase(Grammar, [8]).
surface_check(grammar_negation, X) :- phrase(grammar_guard(X), [8]).
surface_check(grammar_runtime_negation, X) :- phrase((\+ [0], token(X)), [7]).
surface_check(once_retry, X) :- (once(member(Y, [1,2])), Y = 2, X = 1; X = 7).
surface_check(negation_undo, X) :- \+ (X = 1, !, fail), var(X), X = 8.
surface_check(negation_exception, X) :- catch(\+ throw(stop), stop, X = 9).
surface_check(non_unifiable_undo, X) :- pair(X, 1) \= pair(3, 2), var(X), X = 8.
surface_check(collection_order, X) :- findall(Y, member(Y, [4,2,4]), Bag), var(Y), member(X, Bag).
surface_check(collection_empty, X) :- findall(Y, fail, []), var(Y), X = 7.
surface_check(collection_variables, X) :-
    findall(pair(Y,Y), member(_, [1,2]), [pair(A,7),pair(B,8)]), var(Y), X is A * 10 + B.
surface_check(collection_exception, X) :-
    catch(findall(Y, (Y = 1; throw(stop)), _), stop, X = 9), var(Y).
surface_check(copy_sharing, X) :- copy_term(pair(Y,Y), pair(X,7)), var(Y).
surface_check(iso_float_literals, X) :-
    N = 1.25e1, float(N), N == 12.50, 1.0 =:= 1, 1.0 \== 1,
    atom('1.0'), '1.0' \== 1.0, X is round(N + 0.5).
surface_check(iso_float_runtime, X) :-
    Expr = sqrt(9.0) + 1 / 2, call(R is Expr), R == 3.5, number(R), X is floor(R).
surface_check(iso_float_index, X) :- iso_float_key(1.00, X), node(1.0) = node(1.00).
surface_check(iso_static_ops, X) :-
    T = a joins b joins c, T == joins(joins(a,b),c),
    U = a chains b chains c, U == chains(a,chains(b,c)),
    V = badge badge a done done, V == badge(badge(done(done(a)))),
    current_op(500, yfx, joins), X = 7.
surface_check(iso_runtime_ops, X) :-
    op(450, xfy, [stacks, ladders]), current_op(450, xfy, stacks), current_op(450, xfy, ladders),
    open('out/surface-operators.pl', write, W),
    write(W, 'a stacks b stacks c'), put_code(W, 46), nl(W),
    writeq(W, stacks(stacks(a,b),c)), put_code(W, 46), nl(W),
    writeq(W, 3.25), put_code(W, 46), nl(W), close(W),
    open('out/surface-operators.pl', read, R), read(R, stacks(a,stacks(b,c))),
    read(R, stacks(stacks(a,b),c)), read(R, F), close(R),
    F == 3.25, op(0, xfy, [stacks, ladders]), \+ current_op(_, _, stacks), X is floor(F * 4).
surface_check(iso_reflection, X) :-
    functor(T, packet, 2), compound(T), callable(T), arg(1, T, 7), arg(2, T, V), var(V),
    T =.. [packet,7,9], T == packet(7,9), functor('_atom', Name, 0), atom(Name),
    U =.. [2.0], atomic(U), \+ callable(U), X is V.
surface_check(iso_identity, X) :-
    term_variables(pair(A,pair(B,A)), [U,V]), U \== V, U == A, V == B, pair(A,A) == pair(U,U),
    z @< f(a), f(z) @< g(a), compare(=, f(A), f(A)), \+ ground(f(A)), X = 8.
surface_check(iso_occurs_check, X) :-
    \+ unify_with_occurs_check(pair(Y,Y), pair(f(Z),Z)), var(Y), var(Z),
    unify_with_occurs_check(Y, f(a)), ground(Y), acyclic_term(Y), X = 7.
surface_check(iso_term_error, X) :- catch(arg(1, a, _), error(type_error(compound, a), _), X = 9).
surface_check(iso_bag_groups, X) :- bagof(Y, iso_pair(Key,Y), Bag), member(Y, Bag), X is Key * 10 + Y.
surface_check(iso_bag_exists, X) :- bagof(Y, Key^iso_pair(Key,Y), Bag), var(Key), member(X, Bag).
surface_check(iso_set_groups, X) :- setof(Y, iso_pair(Key,Y), Set), member(Y, Set), X is Key * 10 + Y.
surface_check(iso_set_empty, X) :- \+ bagof(_, fail, _), \+ setof(_, fail, _), X = 7.
surface_check(iso_bag_alias, X) :-
    bagof(Y, (Key = pair(A,A), (Y = A; Y = A)), [U,V]), U == V, Key = pair(U,8), X is V.
surface_check(iso_atom_splits, X) :- atom_concat(Left, _, abc), atom_length(Left, X).
surface_check(iso_atom_same_split, X) :- atom_concat(Half, Half, abab), Half == ab, atom_length(Half, X).
surface_check(iso_sub_atom_occurrences, X) :- sub_atom(banana, B,L,_,ana), X is B * 10 + L.
surface_check(iso_sub_atom_order, X) :- sub_atom(ab,B,L,A,_), X is B * 100 + L * 10 + A.
surface_check(iso_atom_chars_codes, X) :-
    atom_chars(Word, [p,r,o]), atom_codes(Word, [112,114,111]), char_code(z,C),
    char_code(L,C), L == z, atom_length(Word, N), X is C + N.
surface_check(iso_number_chars_codes, X) :-
    number_chars(N, ['-','1','2','.','5']), float(N), number_codes(N, [45,49,50,46,53]),
    number_codes(I, [32,52,50]), integer(I), number_chars(I, ['4','2']), X is round(I - N).
surface_check(iso_atom_type_error, X) :- catch(atom_codes(f(2),_), error(type_error(atom,f(2)),_), X = 7).
surface_check(iso_char_type_error, X) :- catch(char_code(ab,_), error(type_error(character,ab),_), X = 8).
surface_check(iso_binary_stream, X) :- iso_binary_stream(X).
surface_check(iso_stream_alias, X) :-
    open('out/surface-atom-stream.pl', write, W, [alias(iso_out), type(text)]),
    put_char(iso_out,a), put_char(iso_out,b), close(W,[force(true)]),
    open('out/surface-atom-stream.pl', read, R, [alias(iso_in), type(text)]),
    stream_property(_,alias(iso_in)), stream_property(R,input),
    peek_char(iso_in,a), get_char(iso_in,a), get_char(iso_in,b), get_char(iso_in,end_of_file),
    at_end_of_stream(iso_in), close(iso_in), X = 7.
surface_check(iso_stream_eof_error, X) :-
    open('out/surface-eof-stream.pl', write, W), close(W),
    open('out/surface-eof-stream.pl', read, R, [eof_action(error)]),
    stream_property(R,eof_action(error)), get_code(R,-1),
    catch(get_code(R,_),error(permission_error(input,past_end_of_stream,_),_),X=9), close(R).
surface_check(iso_closed_stream_error, X) :-
    open('out/surface-eof-stream.pl', write, W), close(W),
    catch(flush_output(W),error(existence_error(stream,_),_),X=8).
surface_check(iso_database_reflection, X) :-
    assertz((iso_added(Key,Value) :- Value is Key + 3)), current_predicate(iso_added/2),
    clause(iso_added(4,X), Body), call(Body), abolish(iso_added/2), \+ current_predicate(iso_added/2).
surface_check(iso_database_recreate, X) :-
    assertz(iso_recreated(7)), abolish(iso_recreated/1), \+ current_predicate(iso_recreated/1),
    assertz(iso_recreated(8)), Goal = iso_recreated(X), call(Goal), abolish(iso_recreated/1).
surface_check(iso_runtime_consult, X) :-
    consult('native-consult-fixture.pl'), consult('native-consult-fixture.pl'),
    current_predicate(loaded_score/1), Goal = loaded_score(X), call(Goal).
surface_check(iso_read_options, X) :-
    open('out/surface-read-options.pl', write, W),
    write_term(W, 'pair(A,A,B).', [quoted(false),ignore_ops(true)]), nl(W), close(W),
    open('out/surface-read-options.pl', read, R),
    read_term(R, pair(Y,Y,Z), [variables(Vars),variable_names(Names),singletons(Single)]), close(R),
    Vars = [Y,Z], Names = ['A'=Y,'B'=Z], Single = ['B'=Z], Y = 4, Z = 2, X is Y * 10 + Z.
surface_check(iso_sort_terms, X) :-
    sort([4,1,4,2], Values), Values = [A,B,C],
    keysort([2-b,1-a,2-c,2-b], Pairs), Pairs == [1-a,2-b,2-c,2-b], X is A * 100 + B * 10 + C.
surface_check(iso_repeat_cut, X) :- repeat, !, X = 7.
surface_check(iso_bit_arithmetic, X) :-
    A is 3 << 4, B is (\ 2) /\ 7, C is 32 >> 3,
    X is A + B + C + sign(-5), min(2,7) =:= 2, max(2,7) =:= 7.
surface_check(iso_double_quotes, X) :-
    "AB" = [X,66], current_prolog_flag(double_quotes, codes).
surface_check(iso_lexical_constants, X) :-
    X is 0x2a + 0o10 + 0b10 + 0'Z + 0'\x41\, char_code('\x42\',66), char_code('\103\',67).
surface_check(iso_static_conversion, X) :- iso_static_conversion(yulu, 'zulu'), X=7.
surface_check(iso_stream_conversion, X) :-
    open('out/surface-char-conversion.pl', write, W),
    write(W, 'tag(zulu,\'zulu\',0x2a,0\'A).'), nl(W), close(W),
    char_conversion(z,y), current_char_conversion(z,y), set_prolog_flag(char_conversion,on),
    open('out/surface-char-conversion.pl', read, R), read(R,tag(yulu,'zulu',N,M)), close(R),
    set_prolog_flag(char_conversion,off), char_conversion(z,z), \+ current_char_conversion(z,y), X is N + M.
surface_check(iso_invalid_callable, X) :- catch(call(5),error(type_error(callable,5),_),X=7).
surface_check(iso_invalid_evaluable, X) :- catch(_ is missing_eval(1),error(type_error(evaluable,missing_eval/1),_),X=8).
surface_check(iso_code_error_preserves_input, X) :-
    open('out/surface-code-error.pl',write,W), put_code(W,65), close(W),
    open('out/surface-code-error.pl',read,R),
    catch(get_code(R,bad),error(type_error(Expected,bad),_),(Expected=integer;Expected=character)),
    get_code(R,X), close(R).
surface_check(iso_initialization_order, X) :- iso_init_state(X).
surface_check(iso_flag_rounding, X) :- current_prolog_flag(integer_rounding_function,toward_zero), X is -7 // 3.
surface_check(iso_flag_value_instantiation, X) :-
    catch(set_prolog_flag(double_quotes,_),error(instantiation_error,_),X=7).
surface_check(iso_flag_name_type, X) :-
    catch(current_prolog_flag(1,_),error(type_error(atom,1),_),X=8).
surface_check(iso_flag_limits, X) :-
    current_prolog_flag(bounded, IsBounded),
    (IsBounded == true -> current_prolog_flag(min_integer,Low), current_prolog_flag(max_integer,High), Low < 0, High > 0; IsBounded == false),
    current_prolog_flag(max_arity, A), (A == unbounded; integer(A), A > 0),
    current_prolog_flag(debug, Debug), (Debug == off; Debug == false), current_prolog_flag(unknown,error), X=7.
surface_check(iso_operator_priority_error, X) :-
    catch(op(1201,xfy,bad_priority),error(domain_error(operator_priority,1201),_),X=9).
surface_check(pattern_body_binding, X) :-
    T = pair(X,X), pair(7,X) = T.
surface_check(pattern_body_rollback, X) :- body_pattern_try(pair(7,9), X).
surface_check(collection_mixed_answers, X) :-
    findall(A, (member(A,[1,2,3,4,5,6,7,8,9]); A=pair(V,V)), Answers),
    Answers = [1,2,3,4,5,6,7,8,9,pair(L,R)], L == R, var(L), X=9.
surface_check(collection_short_set, X) :-
    setof(A, member(A,[8,1,8,2]), Set), Set = [1,2,X].

surface_check(iso_quote_flag, X) :-
    open('out/surface-quote-options.pl', write, W),
    write(W, '"AB".'), nl(W), close(W),
    set_prolog_flag(double_quotes, chars), current_prolog_flag(double_quotes, chars),
    open('out/surface-quote-options.pl', read, R), read(R, [A,B]), close(R),
    set_prolog_flag(double_quotes, codes), char_code(A,65), char_code(B,X).

body_pattern_try(T, X) :- T = pair(X,8).
body_pattern_try(_, 13).

iso_binary_stream(X) :-
    open('out/surface-byte-stream.bin', write, _, [type(binary), alias(iso_bytes)]),
    put_byte(iso_bytes,200), put_byte(iso_bytes,55), close(iso_bytes),
    open('out/surface-byte-stream.bin', read, R, [type(binary), alias(iso_bytes)]),
    stream_property(R,type(binary)), stream_property(R,mode(read)), stream_property(R,reposition(true)),
    stream_property(R,position(Pos)), peek_byte(iso_bytes,200), get_byte(iso_bytes,200), get_byte(iso_bytes,55),
    set_stream_position(R,Pos), get_byte(iso_bytes,Again), close(R), X is Again + 55.

surface_output(run, X) :-
    peek_code(65), get_code(65), read(item(A, X)), A = 7,
    writeq('two words'), put_code(32), write([X,2]), nl, flush_output,
    read(Fresh), writeq(Fresh), nl,
    read(end_of_file).

surface_file(swi, X) :- file_roundtrip('out/surface-files-swi.pl', X).
surface_file(gnu, X) :- file_roundtrip('out/surface-files-gnu.pl', X).
surface_file(cpp, X) :- file_roundtrip('out/surface-files-cpp.pl', X).

file_roundtrip(Path, X) :-
    current_output(OldOutput),
    open(Path, write, W), set_output(W), writeq(packet(7, 'two words')), put_code(46), nl,
    set_output(OldOutput), close(W),
    open(Path, append, A), write(A, item(9)), put_code(A, 46), nl(A), flush_output(A), close(A),
    current_input(OldInput),
    open(Path, read, R), set_input(R), read(packet(First, 'two words')),
    set_input(OldInput), read(R, item(Second)), read(R, end_of_file), close(R),
    X is First * 10 + Second.
