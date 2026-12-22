#pragma once

#include <cstring>

//These read and write the structure as an integer. The structure may be less
//aligned than the integer, so its bytes are copied.

template<typename IntType>
struct convertible
{
	typedef IntType IntegerType;

	operator IntegerType() const
	{
		IntegerType value;
		memcpy(&value, static_cast<const void*>(this), sizeof(value));
		return value;
	}

	convertible& operator <<=(IntegerType value)
	{
		memcpy(static_cast<void*>(this), &value, sizeof(value));
		return (*this);
	}
};

template<typename ConvertibleType>
inline ConvertibleType make_convertible(typename ConvertibleType::IntegerType value)
{
	static_assert(sizeof(typename ConvertibleType::IntegerType) == sizeof(ConvertibleType), "Convertible structure size must be the same as integer type.");
	ConvertibleType result = ConvertibleType();
	memcpy(static_cast<void*>(&result), &value, sizeof(value));
	return result;
}
