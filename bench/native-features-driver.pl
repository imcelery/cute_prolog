:- include('native-features.pl').
:- include('query-timing.pl').

feature_spec(arithmetic, 1000).
feature_spec(cut, 20000).
feature_spec(dynamic, 1000).
feature_spec(runtime_rule, 2000).
feature_spec(variable_fact, 2000).
feature_spec(reused_rule, 20000).
feature_spec(disjunction, 12000).
feature_spec(conditional, 16000).
feature_spec(meta_call, 16000).
feature_spec(exception, 10000).

feature_checks :-
    ( check_name(Name),
      findall(X, feature_check(Name, X), Answers),
      write(Name), print_answers(Answers), nl,
      fail
    ; true
    ).

check_name(signed).
check_name(precedence).
check_name(cut_failure).
check_name(cut_nested).
check_name(cut_twice).
check_name(snapshot).
check_name(lifecycle).
check_name(retract_backtrack).
check_name(nested).
check_name(retractall_binding).
check_name(initial_rule).
check_name(fresh_fact).
check_name(copied_rule).
check_name(rule_cut).
check_name(retract_rule).
check_name(rule_snapshot).
check_name(rule_update).
check_name(nested_fresh).
check_name(rule_recursion).
check_name(or_order).
check_name(or_rewind).
check_name(or_cut).
check_name(or_cut_boundary).
check_name(if_first).
check_name(if_no_else).
check_name(if_else).
check_name(if_cond_cut).
check_name(if_then_cut).
check_name(meta_var).
check_name(meta_cut).
check_name(meta_fail_cut).
check_name(catcher_rewind).
check_name(catcher_rethrow).
check_name(catcher_recovery_throw).
check_name(catcher_continuation).
check_name(catcher_arithmetic).
check_name(catcher_instantiation).
check_name(catcher_vars).
check_name(catcher_shared_goal).
check_name(rule_control).

feature_main(Clock) :-
    feature_checks,
    ( feature_spec(Name, N),
      findall(X, feature_case(Name, X), Answers),
      write(answers), write(','), write(Name), print_answers(Answers), nl,
      recursive_samples(Clock, Name, N, 1, feature_case(Name, X), X),
      fail
    ; true
    ).
