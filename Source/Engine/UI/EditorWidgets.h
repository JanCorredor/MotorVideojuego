#pragma once

#include "../Scene/GameObjects/Components/Component.h"

// Ayudantes de dibujo que comparten varias ventanas del editor
namespace EditorWidgets
{
	inline const char* GetComponentTypeName(ComponentType type)
	{
		switch (type)
		{
		case COMPONENT_TRANSFORM: return "Transform";
		case COMPONENT_MESH:      return "Mesh";
		case COMPONENT_MATERIAL:  return "Texture & Material";
		case COMPONENT_CAMERA:    return "Camera";
		default:                  return "Component";
		}
	}
}
