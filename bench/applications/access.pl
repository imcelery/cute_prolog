:- dynamic(audit_account/2).
:- dynamic(audit_resource/2).
:- dynamic(audit_grant/2).
:- dynamic(audit_deny/2).

audit_allowed(User, Resource) :-
    audit_account(User, Team),
    audit_resource(Resource, Owner),
    \+ audit_deny(User, Resource),
    (Team = Owner -> true ; audit_grant(User, Resource)).

audit_workload(Count) :-
    findall(User-Resource, audit_allowed(User, Resource), Allowed),
    length(Allowed, Count).
