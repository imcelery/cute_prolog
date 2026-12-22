:- dynamic(scratch/2).
:- dynamic(visible/1).
:- dynamic(nested/1).
:- dynamic(staged/1).
:- dynamic(diagonal/2).
:- dynamic(chain/2).
:- dynamic(reused/1).

scratch(0, 0).
staged(X) :- base_value(A), X is A * 2.
reused(X) :- base_value(A), X is A + 3.

feature_case(arithmetic, X) :- sum_steps(600, 0, X).
feature_case(cut, X) :- choose_then(X).
feature_case(dynamic, X) :-
    retractall(scratch(_, _)),
    fill(32),
    retract(scratch(24, X)),
    asserta(scratch(24, X)).
feature_case(runtime_rule, X) :-
    retractall(staged(_)),
    assertz((staged(Y) :- base_value(A), Y is A + 3)),
    staged(X).
feature_case(variable_fact, X) :-
    retractall(diagonal(_, _)),
    assertz(diagonal(V, V)),
    diagonal(5, 5),
    diagonal(13, X).
feature_case(reused_rule, X) :- reused(X).
feature_case(disjunction, X) :- (later(X); candidate(X)).
feature_case(conditional, X) :-
    candidate(A),
    (A > 3 -> X is A + 10; X = A).
feature_case(meta_call, X) :- make_goal(X, Goal), call(Goal).
feature_case(exception, X) :-
    catch((later(A), A = 2, throw(payload(A))), payload(X), true).

make_goal(X, later(X)).

base_value(1).
base_value(4).
base_value(4).

sum_steps(0, Acc, Acc).
sum_steps(N, Acc, X) :-
    N > 0,
    Next is N - 1,
    B is (Acc * 7 + N) mod 1009,
    sum_steps(Next, B, X).

fill(0).
fill(N) :-
    N > 0,
    Value is N * 3 + 1,
    assertz(scratch(N, Value)),
    Next is N - 1,
    fill(Next).

candidate(1).
candidate(2).
candidate(3).
candidate(4).
candidate(5).
candidate(6).
later(1).
later(2).
choose_then(X) :- candidate(A), A > 2, !, later(B), X is A * 10 + B.
choose_then(99).

feature_check(signed, X) :-
    Expr = (-17 div 5 + abs(-6)) * 2 + (-17 mod 5),
    X is Expr,
    X =:= 7, X =\= 8, X >= 7, X =< 7, X < 8,
    -17 rem 5 =:= -2, -17 // 5 =:= -3.
feature_check(precedence, X) :- X is 9 - 4 - 2 + 3 * 2.
feature_check(cut_failure, X) :- doomed(X).
feature_check(cut_nested, X) :- later(A), inner(B), X is A * 10 + B.
feature_check(cut_twice, X) :- candidate(A), A > 2, !, candidate(B), B > 4, !, later(C), X is A * 100 + B * 10 + C.
feature_check(snapshot, X) :-
    retractall(visible(_)),
    assertz(visible(1)), assertz(visible(2)),
    visible(X), change(X).
feature_check(lifecycle, X) :-
    retractall(visible(_)),
    assertz(visible(2)), asserta(visible(1)), assertz(visible(2)),
    retract(visible(2)), !, visible(X).
feature_check(retract_backtrack, X) :-
    retractall(visible(_)),
    assertz(visible(1)), assertz(visible(1)), assertz(visible(2)),
    retract(visible(X)).
feature_check(nested, X) :-
    retractall(nested(_)), assertz(nested(tree(7))),
    nested(tree(X)).
feature_check(retractall_binding, X) :-
    retractall(nested(_)), assertz(nested(tree(5))),
    retractall(nested(tree(X))), X = 9.
feature_check(initial_rule, X) :- staged(X).
feature_check(fresh_fact, X) :-
    retractall(diagonal(_, _)), assertz(diagonal(V, V)), V = 99,
    diagonal(5, 5), diagonal(13, X).
feature_check(copied_rule, X) :-
    retractall(staged(_)),
    Captured = 7,
    Clause = (staged(R) :- base_value(B), R is B + Captured),
    assertz(Clause),
    R = 999,
    staged(X).
feature_check(rule_cut, X) :-
    retractall(staged(_)),
    assertz((staged(R) :- base_value(A), !, later(B), R is A * 10 + B)),
    assertz(staged(99)),
    later(Outer), staged(Inner), X is Outer * 100 + Inner.
feature_check(retract_rule, X) :-
    retractall(staged(_)),
    assertz((staged(A) :- base_value(A))), assertz(staged(99)),
    retract((staged(B) :- base_value(B))), !, staged(X).
feature_check(rule_snapshot, X) :-
    retractall(staged(_)),
    assertz((staged(R) :- base_value(R))),
    staged(X), replace_staged(X).
feature_check(rule_update, X) :-
    retractall(visible(_)), retractall(staged(_)),
    assertz((staged(R) :- asserta(visible(42)), R = 1)),
    staged(1), visible(X).
feature_check(nested_fresh, X) :-
    retractall(diagonal(_, _)),
    assertz(diagonal(pair(A,A), A)),
    diagonal(pair(2,2), 2), diagonal(pair(7,7), X).
feature_check(rule_recursion, X) :-
    retractall(chain(_, _)), assertz(chain(0, 0)),
    assertz((chain(N, V) :- N > 0, M is N - 1, chain(M, R), V is R + N)),
    chain(4, X).
feature_check(or_order, X) :- (X = 1; X = 2; X = 1).
feature_check(or_rewind, X) :- (X = 1, fail; X = 2).
feature_check(or_cut, X) :- (later(X), !; X = 99).
feature_check(or_cut_boundary, X) :- or_cut_rule(X).
feature_check(if_first, X) :-
    (candidate(A), A > 2 -> later(B), X is A * 10 + B; X = 99).
feature_check(if_no_else, X) :- (candidate(1) -> fail; X = 99).
feature_check(if_else, X) :- (candidate(7) -> X = 7; X = 8).
feature_check(if_cond_cut, X) :- later(A), (A = 1, !, fail -> X = 99; X = A).
feature_check(if_then_cut, X) :- later(A), (true -> !, X = A; X = 99).
feature_check(meta_var, X) :- Goal = (later(X); X = 7), call(Goal).
feature_check(meta_cut, X) :- later(A), call((later(B), !)), X is A * 10 + B.
feature_check(meta_fail_cut, X) :- (call((!, fail)); X = 8).
feature_check(catcher_rewind, X) :- catch((A = 1, throw(ball(7))), ball(B), (A = B, X = A)).
feature_check(catcher_rethrow, X) :- catch(catch(throw(ball(7)), other(_), fail), ball(X), true).
feature_check(catcher_recovery_throw, X) :-
    catch(catch(throw(known), known, throw(ball(9))), ball(X), true).
feature_check(catcher_continuation, X) :-
    catch((catch(true, ball(_), fail), throw(ball(11))), ball(X), true).
feature_check(catcher_arithmetic, X) :-
    later(A), catch(_ is 1 // (A - 1), error(evaluation_error(zero_divisor), _), X = 5), X = 5.
feature_check(catcher_instantiation, X) :-
    catch(call(_), error(instantiation_error, _), X = 6).
feature_check(catcher_vars, X) :-
    catch(throw(pair(Y, Y)), pair(A, B), (A = 4, B = X)).
feature_check(catcher_shared_goal, X) :-
    catch(catch((A = 1, throw(ball(7))), ball(A), X = A), ball(B), X is B + 100).
feature_check(rule_control, X) :-
    retractall(staged(_)),
    assertz((staged(R) :- catch((call(later(V)), (V = 1 -> throw(ball(V)); R = 2)), ball(R), true))),
    staged(X).

doomed(X) :- candidate(X), !, fail.
doomed(99).
inner(X) :- candidate(X), !.
change(1) :- retract(visible(2)), !, assertz(visible(3)).
change(2).
replace_staged(1) :- retractall(staged(_)), assertz(staged(99)), !.
replace_staged(4).
or_cut_rule(X) :- later(X), (X = 1, !, fail; true).
or_cut_rule(99).
