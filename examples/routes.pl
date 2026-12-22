edge(moscow, kazan).
edge(kazan, samara).
edge(moscow, tver).

route(From, To) :- edge(From, To).
route(From, To) :- edge(From, Via), route(Via, To).
