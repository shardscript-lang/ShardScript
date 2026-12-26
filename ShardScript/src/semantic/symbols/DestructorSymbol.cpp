#include <shard/semantic/symbols/DestructorSymbol.hpp>

#include <gmt/Interner.hpp>

using namespace shard;

DestructorSymbol::DestructorSymbol(SyntaxSymbol* parent)
	: MethodSymbol(gmt::intern(L"drop"), SyntaxKind::DestructorDeclaration, parent) { }
