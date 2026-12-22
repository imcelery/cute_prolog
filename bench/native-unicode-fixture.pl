:- module(native_unicode_fixture, [unicode_token/1]).
:- char_conversion('\u03b1', a).
:- char_conversion(z, '\u03b2').
:- set_prolog_flag(char_conversion, on).
unicode_token(α).
unicode_token(z).
unicode_token('α').
:- set_prolog_flag(char_conversion, off).
:- char_conversion('\u03b1', '\u03b1').
:- char_conversion(z, z).
