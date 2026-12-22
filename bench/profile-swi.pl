:- use_module(library(prolog_profile)).
:- use_module(library(prolog_jiti)).
:- include('bench.pl').

% Print the profile explicitly so the benchmark also works without a console GUI.
prolog:show_profile_hook(_).

diagnose :-
    work(index_first, 10000, _),
    work(index_second, 10000, _),
    jiti_list(first_key/2),
    jiti_list(second_key/2),
    profile((work(unify, 5000000, _),
             work(unify_control, 5000000, _),
             work(arithmetic, 5000000, _),
             work(backtrack, 5000000, _),
             work(index_second, 500000, _)),
            [time(wall), exact(true)]),
    profile_data(Data),
    Summary = Data.summary,
    NetTicks is Summary.ticks - Summary.accounting,
    findall(Ticks-Predicate,
            ( member(Node, Data.nodes),
              Ticks = Node.ticks_self,
              Ticks > 0,
              Predicate = Node.predicate
            ),
            Costs),
    sort(1, @>=, Costs, Sorted),
    format('~nSWI profile, self time (~3f s including profiler overhead)~n', [Summary.time]),
    forall(member(Ticks-Predicate, Sorted),
           ( Share is 100 * Ticks / NetTicks,
             format('~1f% ~w~n', [Share, Predicate])
           )),
    vm_list(unpack/2),
    vm_list(unpack_value/2).
