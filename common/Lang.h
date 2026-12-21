// Texte der Suite-Programme: nur Deutsch.
// Die Sprachumschaltung (Deutsch / Englisch) ist entfernt. lang::Tr(text) gibt den Text unveraendert zurueck;
// der Aufruf bleibt erhalten, damit die vielen Stellen im Code nicht angefasst werden muessen.
#pragma once

#include <string>

namespace lang {

inline std::wstring Tr(const std::wstring& t) { return t; }
inline std::wstring Tr(const wchar_t* t) { return t ? std::wstring(t) : std::wstring(); }

}  // namespace lang
