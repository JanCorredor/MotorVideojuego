#include "TransformComponent.h"
#include "../GameObject.h"
#include "../../../../Utils/JsonHelpers.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <stack>
#include <vector>

std::unique_ptr<Component> TransformComponent::Clone(GameObject* newOwner) const
{
	auto clone = std::make_unique<TransformComponent>(newOwner);
	clone->SetPosition(position);
	clone->SetRotation(rotation);
	clone->SetScale(scale);
	if (!active) clone->Disable();
	return clone;
}

void TransformComponent::Save(nlohmann::json& out) const
{
	out["active"] = active;
	out["position"] = JsonHelpers::FromVec3(position);
	out["rotation"] = JsonHelpers::FromVec3(rotation);
	out["scale"] = JsonHelpers::FromVec3(scale);
}

void TransformComponent::Load(const nlohmann::json& in)
{
	active = JsonHelpers::Get(in, "active", true);
	SetPosition(JsonHelpers::GetVec3(in, "position", glm::vec3(0.0f)));
	SetRotation(JsonHelpers::GetVec3(in, "rotation", glm::vec3(0.0f)));
	SetScale(JsonHelpers::GetVec3(in, "scale", glm::vec3(1.0f)));
}

const glm::mat4& TransformComponent::GetWorldMatrix() const
{
	if (worldDirty)
	{
		std::stack<const TransformComponent*> chain;
		const TransformComponent* currTrans = this;
		while (currTrans != nullptr && currTrans->worldDirty)
		{
			chain.push(currTrans);
			const GameObject* p = currTrans->owner ? currTrans->owner->GetParent() : nullptr;
			currTrans = nullptr;
			while (p != nullptr)
			{
				if (const TransformComponent* pt = p->GetComponent<TransformComponent>())
				{
					currTrans = pt;
					break;
				}
				p = p->GetParent();
			}
		}

		while (!chain.empty())
		{
			const TransformComponent* t = chain.top();
			chain.pop();

			glm::mat4 parentWorld = glm::mat4(1.0f);
			const GameObject* p = t->owner ? t->owner->GetParent() : nullptr;
			while (p != nullptr)
			{
				if (const TransformComponent* pt = p->GetComponent<TransformComponent>())
				{
					parentWorld = pt->worldMatrix;
					break;
				}
				p = p->GetParent();
			}

			t->worldMatrix = parentWorld * t->GetLocalModelMatrix();
			t->worldDirty = false;
		}
	}
	return worldMatrix;
}

void TransformComponent::InvalidateWorld()
{
	// Si ya estaba sucio, por la invariante sus descendientes también lo están
	if (worldDirty) return;
	worldDirty = true;

	if (owner == nullptr) return;

	std::stack<GameObject*> stack;
	const std::vector<GameObject*>& initialChildren = owner->GetChildren();
	for (size_t i = initialChildren.size(); i > 0; --i)
	{
		stack.push(initialChildren[i - 1]);
	}

	while (!stack.empty())
	{
		GameObject* current = stack.top();
		stack.pop();
		if (!current) continue;

		if (TransformComponent* t = current->GetComponent<TransformComponent>())
		{
			if (t->IsWorldDirty()) continue;
			t->SetWorldDirty();
		}

		const std::vector<GameObject*>& children = current->GetChildren();
		for (size_t i = children.size(); i > 0; --i)
		{
			stack.push(children[i - 1]);
		}
	}
}

bool TransformComponent::DecomposeLocalMatrix(const glm::mat4& localMatrix, glm::vec3& outPosition, glm::vec3& outRotation, glm::vec3& outScale) const
{
	// Cada una de las tres primeras columnas es un eje de la rotación por la escala de ese eje
	glm::mat4 rotationOnly(1.0f);
	glm::vec3 newScale(1.0f);
	for (int axis = 0; axis < 3; ++axis)
	{
		const glm::vec3 column = glm::vec3(localMatrix[axis]);
		const float length = glm::length(column);
		if (!(length > 1e-6f)) return false; // escala nula (o NaN): no se puede sacar la rotación

		const float sign = (scale[axis] < 0.0f) ? -1.0f : 1.0f;
		newScale[axis] = length * sign;
		rotationOnly[axis] = glm::vec4(column / (length * sign), 0.0f);
	}

	// Mismo orden que GetLocalModelMatrix: Rx * Ry * Rz
	float x = 0.0f, y = 0.0f, z = 0.0f;
	glm::extractEulerAngleXYZ(rotationOnly, x, y, z);
	const glm::vec3 newRotation = glm::degrees(glm::vec3(x, y, z));
	const glm::vec3 newPosition = glm::vec3(localMatrix[3]);

	const auto isFinite = [](const glm::vec3& v) { return !glm::any(glm::isnan(v)) && !glm::any(glm::isinf(v)); };
	if (!isFinite(newPosition) || !isFinite(newRotation) || !isFinite(newScale)) return false;

	outPosition = newPosition;
	outRotation = newRotation;
	outScale = newScale;
	return true;
}
