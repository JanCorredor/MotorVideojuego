#pragma once

#include "../../../Utils/UUID.h"
#include "./Components/Component.h"
#include "../../ResourceManagement/Resource.h"
#include <glm/glm.hpp>
#include <vector>
#include <string>
#include <memory>
#include <array>

#include "../../Geometry/AABB.h"


class TransformComponent;
class MeshComponent;
class MaterialComponent;
class CameraComponent;

class GameObject
{
public:
	GameObject(const std::string& name = "GameObject", GameUUID uuid = GameUUID());
	// Constructor de copia para clonado profundo de componentes con un nuevo UUID
	GameObject(const GameObject& other);
	~GameObject();

	// Operador de asignación por copia (clonado profundo)
	GameObject& operator=(const GameObject& other); 

	// Duplicar el GameObject (clonado profundo de todos sus componentes y nuevo UUID generado)
	std::unique_ptr<GameObject> Duplicate(const std::string& newName = "") const;
	std::unique_ptr<GameObject> Clone(const std::string& newName = "") const;

	// Serialización del GameObject y sus componentes (la jerarquía la guarda la escena)
	void Save(nlohmann::json& out) const;
	void Load(const nlohmann::json& in);

	GameUUID GetUUID() const { return uuid; }

	void Update(float dt);

	// Añadir componente (transferencia directa)
	void AddComponent(std::unique_ptr<Component> component);

	// Eliminar componente por tipo (Transform no se puede eliminar)
	bool RemoveComponent(ComponentType type);
	UID GetLastMeshUID() const { return lastMeshUID; }
	UID GetLastTextureUID() const { return lastTextureUID; }

	Component* GetComponentByType(ComponentType type);
	const Component* GetComponentByType(ComponentType type) const;

	// Orden de componentes en el GameObject / Inspector
	const std::array<ComponentType, COMPONENT_COUNT>& GetComponentOrder() const { return componentOrder; }
	void SetComponentOrder(const std::array<ComponentType, COMPONENT_COUNT>& newOrder) { componentOrder = newOrder; }
	bool SwapComponentOrder(ComponentType typeA, ComponentType typeB);

	// Acceso rápido en O(1) directo sin dynamic_cast
	template <typename T>
	T* GetComponent()
	{
		// Obtenemos el ID de tipo en tiempo de compilación mediante especialización implícita
		constexpr ComponentType typeId = GetComponentTypeID<T>();
		return static_cast<T*>(components[typeId].get());
	}

	template <typename T>
	const T* GetComponent() const
	{
		constexpr ComponentType typeId = GetComponentTypeID<T>();
		return static_cast<const T*>(components[typeId].get());
	}

	// keepWorldTransform = true: se queda donde estaba en el mundo (reparentar en la jerarquía).
	// false: conserva su transform local (objetos nuevos, nodos de modelos y carga de escenas).
	bool SetParent(GameObject* newParent, bool keepWorldTransform = true);
	// Igual, y lo coloca en la posición 'siblingIndex' entre los hijos del nuevo padre (-1 = al final)
	bool SetParent(GameObject* newParent, bool keepWorldTransform, int siblingIndex);
	// Posición entre sus hermanos: orden de la jerarquía, que el .scene guarda por el orden de la lista
	int GetSiblingIndex() const;
	void SetSiblingIndex(int index);
	void RemoveChild(GameObject* child);
	// Solo para borrar: suelta de una pasada los hijos que estén en 'sortedChildren' (ordenado por puntero), sin
	// conservar su transform de mundo. RemoveChild uno a uno recorre todos los hermanos cada vez
	void RemoveChildren(const std::vector<GameObject*>& sortedChildren);

	bool IsDescendantOf(const GameObject* ancestor) const;

	GameObject* GetParent() const { return parent; }
	const std::vector<GameObject*>& GetChildren() const { return children; }

	void SetName(const std::string& n) { if (name != n) { name = n; NotifySceneModified(); } }
	const std::string& GetName() const { return name; }

	bool IsActive() const { return active; }
	void Enable() { if (!this->active) { this->active = true; NotifySceneModified(); } }
	void Disable() { if (this->active) { this->active = false; NotifySceneModified(); } }

	bool IsStatic() const { return isStatic; }
	void SetStatic(bool value, bool applyToChildren = false);

	void NotifySceneModified() const;

	// Activo él y todos sus padres
	bool IsActiveInHierarchy() const;
	bool HasWorldAABB() const;
	AABB GetWorldAABB() const;
	// Mallas activas del objeto y de sus hijos activos (inválida si no hay ninguna)
	AABB GetHierarchyAABB() const;

	glm::mat4 GetWorldMatrix() const;
	void InvalidateWorldTransform();

private:
	// Helper en tiempo de compilación para mapear Tipos C++ a índices del Array
	template<typename T>
	static constexpr ComponentType GetComponentTypeID();

	GameUUID uuid;

	bool active = true;
	bool isStatic = false;
	std::string name;

	// Array fijo indexado por enum ComponentType (COMPONENT_TRANSFORM=0, COMPONENT_MESH=1, etc.)
	// Acceso en O(1) directo sin bucles ni asignaciones dinámicas extra
	std::array<std::unique_ptr<Component>, COMPONENT_COUNT> components;
	std::array<ComponentType, COMPONENT_COUNT> componentOrder = {
		COMPONENT_TRANSFORM,
		COMPONENT_MESH,
		COMPONENT_MATERIAL,
		COMPONENT_CAMERA
	};

	GameObject* parent = nullptr;
	std::vector<GameObject*> children;
	UID lastMeshUID = INVALID_UID;
	UID lastTextureUID = INVALID_UID;
};

// Especializaciones del Helper para resolver tipos en tiempo de compilación
template<> constexpr ComponentType GameObject::GetComponentTypeID<TransformComponent>() { return COMPONENT_TRANSFORM; }
template<> constexpr ComponentType GameObject::GetComponentTypeID<MeshComponent>() { return COMPONENT_MESH; }
template<> constexpr ComponentType GameObject::GetComponentTypeID<MaterialComponent>() { return COMPONENT_MATERIAL; }
template<> constexpr ComponentType GameObject::GetComponentTypeID<CameraComponent>() { return COMPONENT_CAMERA; }
