:- include('query-timing.pl').

surface_spec(modules, 12000).
surface_spec(lists, 8000).
surface_spec(splits, 12000).
surface_spec(codes, 5000).
surface_spec(terms, 5000).
surface_spec(write_terms, 4000).
surface_spec(grammar, 12000).
surface_spec(meta_more, 16000).
surface_spec(file_stream, 150).
surface_spec(collection, 12000).
surface_spec(iso_float, 8000).
surface_spec(iso_terms, 12000).
surface_spec(iso_sets, 6000).
surface_spec(iso_atoms, 15000).
surface_spec(iso_stream_options, 150).

surface_check_name(module_names).
surface_check_name(module_meta).
surface_check_name(qualified_meta).
surface_check_name(module_dynamic).
surface_check_name(member_order).
surface_check_name(memberchk_first).
surface_check_name(reverse_input).
surface_check_name(length_build).
surface_check_name(select_order).
surface_check_name(call_more).
surface_check_name(qualified_more).
surface_check_name(grammar_prefix).
surface_check_name(grammar_choice).
surface_check_name(grammar_generate).
surface_check_name(grammar_condition).
surface_check_name(grammar_cut).
surface_check_name(grammar_variable).
surface_check_name(grammar_negation).
surface_check_name(grammar_runtime_negation).
surface_check_name(once_retry).
surface_check_name(negation_undo).
surface_check_name(negation_exception).
surface_check_name(non_unifiable_undo).
surface_check_name(collection_order).
surface_check_name(collection_empty).
surface_check_name(collection_variables).
surface_check_name(collection_exception).
surface_check_name(copy_sharing).
surface_check_name(iso_float_literals).
surface_check_name(iso_float_runtime).
surface_check_name(iso_float_index).
surface_check_name(iso_static_ops).
surface_check_name(iso_runtime_ops).
surface_check_name(iso_reflection).
surface_check_name(iso_identity).
surface_check_name(iso_occurs_check).
surface_check_name(iso_term_error).
surface_check_name(iso_bag_groups).
surface_check_name(iso_bag_exists).
surface_check_name(iso_set_groups).
surface_check_name(iso_set_empty).
surface_check_name(iso_bag_alias).
surface_check_name(iso_atom_splits).
surface_check_name(iso_atom_same_split).
surface_check_name(iso_sub_atom_occurrences).
surface_check_name(iso_sub_atom_order).
surface_check_name(iso_atom_chars_codes).
surface_check_name(iso_number_chars_codes).
surface_check_name(iso_atom_type_error).
surface_check_name(iso_char_type_error).
surface_check_name(iso_binary_stream).
surface_check_name(iso_stream_alias).
surface_check_name(iso_stream_eof_error).
surface_check_name(iso_closed_stream_error).
surface_check_name(iso_database_reflection).
surface_check_name(iso_database_recreate).
surface_check_name(iso_runtime_consult).
surface_check_name(iso_read_options).
surface_check_name(iso_sort_terms).
surface_check_name(iso_repeat_cut).
surface_check_name(iso_bit_arithmetic).
surface_check_name(iso_double_quotes).
surface_check_name(iso_quote_flag).
surface_check_name(iso_lexical_constants).
surface_check_name(iso_static_conversion).
surface_check_name(iso_stream_conversion).
surface_check_name(iso_invalid_callable).
surface_check_name(iso_invalid_evaluable).
surface_check_name(iso_code_error_preserves_input).
surface_check_name(iso_initialization_order).
surface_check_name(iso_flag_rounding).
surface_check_name(iso_flag_value_instantiation).
surface_check_name(iso_flag_name_type).
surface_check_name(iso_flag_limits).
surface_check_name(iso_operator_priority_error).
surface_check_name(pattern_body_binding).
surface_check_name(pattern_body_rollback).
surface_check_name(collection_mixed_answers).
surface_check_name(collection_short_set).

surface_main(Clock) :-
    ( surface_check_name(Case),
      findall(X, surface_check(Case, X), Answers),
      write(check), write(','), write(Case), print_answers(Answers), nl,
      fail
    ; true
    ),
    ( surface_spec(Name, N),
      findall(X, surface_case(Name, X), Answers),
      write(answers), write(','), write(Name), print_answers(Answers), nl,
      recursive_samples(Clock, Name, N, 1, surface_case(Name, X), X),
      fail
    ; true
    ).
