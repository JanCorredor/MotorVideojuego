#pragma once

#include "../Scene/GameObjects/Components/Component.h"

class GameObject;

// Datos que arrastran las ventanas del editor (drag & drop de ImGui)
namespace EditorDragDrop
{
	struct ComponentDragPayload
	{
		GameObject* sourceObject = nullptr;
		ComponentType type = COMPONENT_TRANSFORM;
	};
}
