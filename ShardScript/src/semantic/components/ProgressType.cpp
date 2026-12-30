#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <shard/libframework/FuncCallState.hpp>
#include <shard/runtime/VirtualMachine.hpp>

#include <array>
#include <cstring>
#include <span>

using namespace shard;

namespace
{
	void invoke_progress_handler(FuncCallState& state, ObjectInstance handler, ObjectInstance value)
	{
		if (handler.is_null())
			return;

		const TypeShape* boxShape = handler.get_concrete_shape();
		StructSymbol* boxType = boxShape != nullptr ? boxShape->get_base_type() : nullptr;

		if (boxType == nullptr)
			return;

		MethodSymbol* target = nullptr;
		ObjectInstance args[2] = { ObjectInstance::null(), ObjectInstance::null() };
		std::size_t argCount = 0;

		if (boxType->get_kind() == SyntaxKind::DelegateType)
		{
			std::memcpy(&target, handler.get_memory(), sizeof(void*));
			args[argCount++] = value;
		}
		else if (!boxType->methods.empty())
		{
			target = boxType->methods.front();
			args[argCount++] = handler;
			args[argCount++] = value;
		}

		if (target == nullptr)
			return;

		InvokeResult result = state.try_invoke_method(target, std::span<const ObjectInstance>(args, argCount));
		state.try_propagate(result);
	}

	// ---- Progress (float) callbacks ----------------------------------------

	void progress_ctor_default(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_HandlerField));
		FieldSymbol* valueField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_ValueField));

		ObjectInstance self = state.self();
		self.set_field(handlerField, ObjectInstance::null());
		self.get_field(valueField).write_float(0.0);
	}

	void progress_ctor_handler(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_HandlerField));
		FieldSymbol* valueField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_ValueField));

		ObjectInstance self = state.self();
		self.set_field(handlerField, state.get_argument(1));
		self.get_field(valueField).write_float(0.0);
	}

	void progress_get_value(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* valueField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_ValueField));

		state.set_return_float(state.self().get_field(valueField).as_float());
	}

	void progress_report(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_HandlerField));
		FieldSymbol* valueField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Progress_ValueField));

		ObjectInstance self = state.self();
		ObjectInstance value = state.get_argument(1);
		self.get_field(valueField).write_float(value.as_float());

		ObjectInstance handler = FieldView(self, handlerField).read();

		if (handler.is_null())
			return;

		ScopedPin handlerPin = state.pin(handler);
		invoke_progress_handler(state, handler, value);
	}

	// ---- Progress<T> callbacks ---------------------------------------------

	void progress_t_ctor_default(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::ProgressT_HandlerField));

		state.self().set_field(handlerField, ObjectInstance::null());
	}

	void progress_t_ctor_handler(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::ProgressT_HandlerField));

		state.self().set_field(handlerField, state.get_argument(1));
	}

	void progress_t_report(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		FieldSymbol* handlerField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::ProgressT_HandlerField));

		ObjectInstance handler = FieldView(state.self(), handlerField).read();

		if (handler.is_null())
			return;

		ScopedPin handlerPin = state.pin(handler);
		invoke_progress_handler(state, handler, state.get_argument(1));
	}
}

void SymbolTable::resolve_progress()
{
	StructSymbol* iProgress = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IProgress));
	StructSymbol* action1 = static_cast<StructSymbol*>(get_standard_type(StandardTypes::Action_1));

	// ---- Progress : IProgress<float> ---------------------------------------
	// Declared first so bare `Progress` resolves to the float implementation
	// constructed from an `Action<float>` lambda.
	{
		SymbolBuilder<StructSymbol> builder(*this, L"Progress", m_rootNamespace);
		StructSymbol* progressType = builder.get();
		progressType->set_accesibility(ACS_PUBLIC);
		progressType->set_linking(LINK_INSTANCE);

		std::array<StructSymbol*, 1> floatArgs = { m_float };
		GenericTypeSymbol* iProgressFloat = find_or_create_generic_type(iProgress, floatArgs);
		GenericTypeSymbol* actionFloat = find_or_create_generic_type(action1, floatArgs);
		NullableTypeSymbol* nullableActionFloat = find_or_create_nullable_type(actionFloat);

		builder.implements(iProgressFloat);

		FieldSymbol* handlerField = builder.add_field(L"_handler", nullableActionFloat, LINK_INSTANCE, ACS_PRIVATE).get();
		FieldSymbol* valueField = builder.add_field(L"_value", m_float, LINK_INSTANCE, ACS_PRIVATE).get();

		set_standard_type(StandardTypes::Progress, progressType);
		set_standard_type(StandardTypes::Progress_HandlerField, handlerField);
		set_standard_type(StandardTypes::Progress_ValueField, valueField);

		builder.add_constructor(ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&progress_ctor_default);

		builder.add_constructor(ACS_PUBLIC)
			.add_parameter(L"handler", actionFloat, ESC_BOUNDED)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&progress_ctor_handler);

		builder.add_property(L"value", m_float, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&progress_get_value);

		builder.add_method(L"report", m_void, LINK_INSTANCE, ACS_PUBLIC)
			.add_parameter(L"value", m_float, ESC_BORROW)
			.set_instance_escape(ESC_BORROW)
			.set_mutates_instance(true)
			.set_callback(&progress_report);
	}

	// ---- Progress<T> : IProgress<T> ----------------------------------------
	{
		SymbolBuilder<StructSymbol> builder(*this, L"Progress", m_rootNamespace);
		StructSymbol* progressTType = builder.get();
		progressTType->set_accesibility(ACS_PUBLIC);
		progressTType->set_linking(LINK_INSTANCE);

		TypeParameterSymbol* tParam = builder.add_type_parameter(L"T").get();
		std::array<StructSymbol*, 1> tArgs = { tParam };
		GenericTypeSymbol* iProgressT = find_or_create_generic_type(iProgress, tArgs);
		GenericTypeSymbol* actionT = find_or_create_generic_type(action1, tArgs);
		NullableTypeSymbol* nullableActionT = find_or_create_nullable_type(actionT);

		builder.implements(iProgressT);

		FieldSymbol* handlerField = builder.add_field(L"_handler", nullableActionT, LINK_INSTANCE, ACS_PRIVATE).get();

		set_standard_type(StandardTypes::Progress_T, progressTType);
		set_standard_type(StandardTypes::ProgressT_HandlerField, handlerField);

		builder.add_constructor(ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&progress_t_ctor_default);

		builder.add_constructor(ACS_PUBLIC)
			.add_parameter(L"handler", actionT, ESC_BOUNDED)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&progress_t_ctor_handler);

		builder.add_method(L"report", m_void, LINK_INSTANCE, ACS_PUBLIC)
			.add_parameter(L"value", tParam, ESC_GLOBAL)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&progress_t_report);
	}
}
