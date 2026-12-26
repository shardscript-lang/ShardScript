#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>

namespace shard
{
	class SHARD_API DestructorSymbol final : public MethodSymbol
	{
	public:
		DestructorSymbol(SyntaxSymbol* parent);
		virtual ~DestructorSymbol() = default;

		DestructorSymbol(const DestructorSymbol& other) = delete;
		DestructorSymbol& operator=(const DestructorSymbol& other) = delete;

		DestructorSymbol(DestructorSymbol&& other) = delete;
		DestructorSymbol& operator=(DestructorSymbol&& other) = delete;
	};
}
