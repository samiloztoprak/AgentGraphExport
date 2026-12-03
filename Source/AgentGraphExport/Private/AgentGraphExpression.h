// Copyright (c) 2026 Şamil Öztoprak. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;

/**
 * Turns the node network feeding a pin into one readable expression, walking pin links backwards.
 * Reroute nodes are transparent. Nodes that have exec pins (Blueprint event/function graphs) are
 * referenced by the id given in NodeIds instead of being inlined.
 */
class FAgentGraphExpression
{
public:
	explicit FAgentGraphExpression(const TMap<const UEdGraphNode*, int32>* InNodeIds = nullptr)
		: NodeIds(InNodeIds)
	{
	}

	/** Expression for the value arriving at an input pin (literal if unlinked). */
	FString FromInputPin(const UEdGraphPin* InputPin, int32 Depth = 0) const;

	/** Short, single line node title. */
	static FString NodeTitle(const UEdGraphNode* Node);

	/** True for nodes that are referenced by id rather than inlined. */
	static bool IsStatement(const UEdGraphNode* Node);

	static bool IsExecPin(const UEdGraphPin* Pin);

	/** Readable pin label; split struct sub pins read "Parent.X" (nested parents chain). */
	static FString PinLabel(const UEdGraphPin* Pin);

	/** Pins never worth printing: hidden, exec, self and world context. */
	static bool IsNoisePin(const UEdGraphPin* Pin);

	/** Maximum length of one expression; longer ones end with "...". */
	static constexpr int32 MaxExpressionLength = 4096;
	/** Maximum pin-link recursion depth. */
	static constexpr int32 MaxDepth = 24;

private:
	FString FromOutputPin(const UEdGraphPin* OutputPin, int32 Depth) const;
	FString BuildFromOutputPin(const UEdGraphPin* OutputPin, const UEdGraphNode* Node, int32 Depth) const;
	FString FromCallFunction(const class UK2Node_CallFunction* Call, const UEdGraphPin* OutputPin, int32 Depth) const;
	FString FromSelect(const class UK2Node_Select* Select, int32 Depth) const;
	FString FromGenericNode(const UEdGraphNode* Node, const UEdGraphPin* OutputPin, int32 Depth) const;
	FString Arguments(const UEdGraphNode* Node, int32 Depth, bool bNamed) const;
	static FString Literal(const UEdGraphPin* Pin);

	static FString Clamp(const FString& Expression);

	const TMap<const UEdGraphNode*, int32>* NodeIds;
	/** Result per output pin: keeps shared sub-expressions linear instead of exponential. */
	mutable TMap<const UEdGraphPin*, FString> Memo;
};
