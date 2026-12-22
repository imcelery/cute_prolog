:- dynamic(routes_edge/2).
:- dynamic(routes_departure/1).

routes_connection(From, To) :- routes_edge(From, To).
routes_connection(From, To) :- routes_edge(From, Transfer), routes_connection(Transfer, To).

routes_reachable(From, Stops) :-
    findall(To, routes_connection(From, To), Arrivals),
    sort(Arrivals, Stops).

routes_workload(Count) :-
    findall(To, (routes_departure(From), routes_reachable(From, Stops), member(To, Stops)), Arrivals),
    length(Arrivals, Count).
