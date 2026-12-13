#pragma once
#include "option.hpp"
#include "result.hpp"
#include "string.hpp"

namespace aura::kernel::lib {

using Error = StringView;

// ---------------------------------------------------------------------------
// Définitions croisées Option ↔ Result
// ---------------------------------------------------------------------------

// --- Option<T>::OkOr -------------------------------------------------------

template <typename T> template <typename E> Result<T, E> Option<T>::OkOr(E err) const & {
	if (IsSome())
		return Result<T, E>(Ok<T>(*value));
	return Result<T, E>(Err<E>(std::move(err)));
}

template <typename T> template <typename E, typename Fn> Result<T, E> Option<T>::OkOrElse(Fn &&fn) const & {
	if (IsSome())
		return Result<T, E>(Ok<T>(*value));
	return Result<T, E>(Err<E>(std::invoke(std::forward<Fn>(fn))));
}

// --- Result<T,E>::Ok() / Error() ---------------------------------------------

template <typename T, typename E> Option<T> Result<T, E>::Ok() const & {
	if (IsOk())
		return Option<T>(Some<T>(std::get<::Ok<T>>(m_data).value));
	return Option<T>(NONE);
}

template <typename T, typename E> Option<E> Result<T, E>::ErrorOption() const & {
	if (IsError())
		return Option<E>(Some<E>(std::get<Err<E>>(m_data).Error));
	return Option<E>(NONE);
}

} /* namesapce aura::kernel::lib */