#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>

#include <shard/LibraryMetadata.hpp>
#include <shard/semantic/SemanticModel.hpp>
#include <shard/libframework/FuncCallState.hpp>
#include <shard/runtime/VirtualMachine.hpp>

#include <cstring>

using namespace shard;

namespace
{
	constexpr std::uint32_t EXCEPTION_MESSAGE_SLOT = 0;
	constexpr std::uint32_t EXCEPTION_STACK_TRACE_SLOT = 1;

	void exception_message_get(FuncCallState& context)
	{
		// get_field returns a view onto the slot storage; reference payloads
		// are pointers and must be dereferenced before boxing the result
		ObjectInstance slot = context.get_argument(0).get_field(EXCEPTION_MESSAGE_SLOT);
		context.set_return(ObjectInstance(slot.get_shape(), slot.as_pointer()));
	}

	void exception_stack_trace_get(FuncCallState& context)
	{
		ObjectInstance self = context.get_argument(0);
		ObjectInstance slot = self.get_field(EXCEPTION_STACK_TRACE_SLOT);
		ObjectInstance current(slot.get_shape(), slot.as_pointer());

		if (current != nullptr)
		{
			context.set_return(current);
			return;
		}

		// Lazily materialize an empty StackTrace for unthrown exceptions
		SymbolTable& table = context.get_vm().get_model().get_table();
		StructSymbol* traceType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackTrace));
		const TypeShape* shape = context.get_type_shape(traceType);
		ObjectInstance emptyTrace = context.get_vm().get_collector().allocate_instance(shape);
		std::memset(emptyTrace.get_memory(), 0, shape->get_size());
		self.set_field(EXCEPTION_STACK_TRACE_SLOT, emptyTrace);
		context.set_return(emptyTrace);
	}

	void exception_stack_trace_set(FuncCallState& context)
	{
		context.get_argument(0).set_field(EXCEPTION_STACK_TRACE_SLOT, context.get_argument(1));
	}

	void exception_ctor_default(FuncCallState& context)
	{
		ObjectInstance self = context.get_argument(0);
		if (self == nullptr)
			return;

		self.set_field(EXCEPTION_MESSAGE_SLOT, context.get_vm().create_string(L""));
		self.set_field(EXCEPTION_STACK_TRACE_SLOT, ObjectInstance::null());
	}

	void exception_ctor_message(FuncCallState& context)
	{
		ObjectInstance self = context.get_argument(0);
		if (self == nullptr)
			return;

		ObjectInstance message = context.get_argument(1);
		if (message == nullptr)
			message = context.get_vm().create_string(L"");

		self.set_field(EXCEPTION_MESSAGE_SLOT, message);
		self.set_field(EXCEPTION_STACK_TRACE_SLOT, ObjectInstance::null());
	}

	FieldSymbol* make_backing_field(SymbolTable& table, StructSymbol* owner, const wchar_t* name, StructSymbol* type)
	{
		FieldSymbol* field = table.emplace<FieldSymbol>(name, owner);
		field->set_return_type(type);
		field->set_accesibility(ACS_PRIVATE);
		field->set_linking(LINK_INSTANCE);

		owner->fields.push_back(field);
		return field;
	}

	void make_throwable_property(SymbolTable& table, StructSymbol* owner, const wchar_t* name, StructSymbol* type, FuncHandler getterCallback, FuncHandler setterCallback = nullptr)
	{
		PropertySymbol* property = table.emplace<PropertySymbol>(name, SyntaxKind::PropertyDeclaration, owner);
		property->set_return_type(type);
		property->set_accesibility(ACS_PUBLIC);
		property->set_linking(LINK_INSTANCE);

		AccessorSymbol* getter = table.emplace<AccessorSymbol>(L"get", property);
		getter->set_return_type(type);
		getter->set_linking(LINK_INSTANCE);
		getter->set_accesibility(ACS_PUBLIC);
		getter->set_calling_convention(CallingConvention::NativeSync);
		getter->set_function_pointer(reinterpret_cast<void*>(getterCallback));
		getter->set_effects_computed(true);

		property->set_getter(getter);

		if (setterCallback != nullptr)
		{
			AccessorSymbol* setter = table.emplace<AccessorSymbol>(L"set", property);
			setter->set_return_type(table.get_void_primitive());
			setter->set_linking(LINK_INSTANCE);
			setter->set_accesibility(ACS_PUBLIC);
			setter->set_calling_convention(CallingConvention::NativeSync);
			setter->set_function_pointer(reinterpret_cast<void*>(setterCallback));
			setter->set_effects_computed(true);

			ParameterSymbol* value = table.emplace<ParameterSymbol>(L"value", setter);
			value->set_type(type);
			setter->on_symbol_declared(value);

			property->set_setter(setter);
		}

		owner->properties.push_back(property);
	}

	void make_exception_constructors(SymbolTable& table, StructSymbol* owner)
	{
		SymbolBuilder<StructSymbol> builder(table, owner);

		builder.add_constructor(ACS_PUBLIC)
			.set_callback(&exception_ctor_default);

		builder.add_constructor(ACS_PUBLIC)
			.add_parameter(L"message", table.get_string_primitive(), EscapeContract::INSTANCE_BOUNDED)
			.set_callback(&exception_ctor_message);
	}

	struct ExceptionLayout
	{
		StructSymbol* type = nullptr;
		FieldSymbol* messageField = nullptr;
		FieldSymbol* stackTraceField = nullptr;
	};

	ExceptionLayout populate_exception_struct(SymbolTable& table, StructSymbol* exception, StructSymbol* throwable)
	{
		exception->interfaces.push_back(throwable);

		StructSymbol* stringType = table.get_string_primitive();
		StructSymbol* stackTraceType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackTrace));

		FieldSymbol* messageField = make_backing_field(table, exception, L"_message", stringType);
		FieldSymbol* stackTraceField = make_backing_field(table, exception, L"_stackTrace", stackTraceType);

		make_throwable_property(table, exception, L"message", stringType, &exception_message_get);
		make_throwable_property(table, exception, L"stackTrace", stackTraceType, &exception_stack_trace_get, &exception_stack_trace_set);
		make_exception_constructors(table, exception);

		return { exception, messageField, stackTraceField };
	}

	ExceptionLayout register_standard_exception(SymbolTable& table, NamespaceSymbol* rootNamespace, StructSymbol* throwable, const wchar_t* name, StandardTypes slot)
	{
		StructSymbol* exception = table.emplace<StructSymbol>(name, SyntaxKind::StructDeclaration, rootNamespace);
		exception->set_accesibility(ACS_PUBLIC);

		ExceptionLayout layout = populate_exception_struct(table, exception, throwable);
		rootNamespace->members.push_back(exception);
		table.set_standard_type(slot, exception);
		return layout;
	}
}

SymbolBuilder<StructSymbol> SymbolBuilder<NamespaceSymbol>::add_exception(std::wstring_view name, SymbolAccesibility access)
{
	SymbolBuilder<StructSymbol> builder(*m_table, name, m_symbol);
	builder.get()->set_linking(LINK_INSTANCE);
	builder.get()->set_accesibility(access);

	StructSymbol* throwable = static_cast<StructSymbol*>(m_table->get_standard_type(StandardTypes::IThrowable));
	populate_exception_struct(*m_table, builder.get(), throwable);
	return builder;
}

void SymbolTable::resolve_exceptions()
{
	StructSymbol* throwable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IThrowable));

	// RuntimeException — general fallback runtime error
	{
		ExceptionLayout layout = register_standard_exception(*this, m_rootNamespace, throwable, L"RuntimeException", StandardTypes::RuntimeException);
		set_standard_type(StandardTypes::RuntimeException_MessageField, layout.messageField);
		set_standard_type(StandardTypes::RuntimeException_StackTraceField, layout.stackTraceField);
	}

	// UndefinedBehaviour — the managed face of native contract violations
	{
		ExceptionLayout layout = register_standard_exception(*this, m_rootNamespace, throwable, L"UndefinedBehaviour", StandardTypes::UndefinedBehaviour);
		set_standard_type(StandardTypes::UndefinedBehaviour_MessageField, layout.messageField);
		set_standard_type(StandardTypes::UndefinedBehaviour_StackTraceField, layout.stackTraceField);
	}

	// Core VM & universal standard exceptions
	register_standard_exception(*this, m_rootNamespace, throwable, L"NullReferenceException", StandardTypes::NullReferenceException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"IndexOutOfRangeException", StandardTypes::IndexOutOfRangeException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"DivideByZeroException", StandardTypes::DivideByZeroException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"OverflowException", StandardTypes::OverflowException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"InvalidCastException", StandardTypes::InvalidCastException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"InvalidOperationException", StandardTypes::InvalidOperationException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"ArgumentException", StandardTypes::ArgumentException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"ArgumentNullException", StandardTypes::ArgumentNullException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"ArgumentOutOfRangeException", StandardTypes::ArgumentOutOfRangeException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"NotSupportedException", StandardTypes::NotSupportedException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"ObjectDisposedException", StandardTypes::ObjectDisposedException);
	register_standard_exception(*this, m_rootNamespace, throwable, L"FormatException", StandardTypes::FormatException);
}
