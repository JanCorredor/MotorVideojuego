#pragma once

#include "../Scene/GameObjects/Components/Component.h"
#include "../ResourceManagement/Resource.h"

#include <algorithm>
#include <cstring>
#include <string>

class GameObject;

// Datos que arrastran las ventanas del editor (drag & drop de ImGui)
namespace EditorDragDrop
{
	struct ComponentDragPayload
	{
		uint64_t sourceUID = 0; // UID y no puntero: el objeto puede borrarse durante el arrastre
		ComponentType type = COMPONENT_TRANSFORM;
	};

	// Assets arrastrados desde la ventana Assets: cada zona acepta solo los tipos que entiende
	constexpr const char* ASSET_TEXTURE = "ASSET_TEXTURE";
	constexpr const char* ASSET_MODEL = "ASSET_MODEL";
	constexpr const char* ASSET_MESH = "ASSET_MESH";     // malla de un modelo desplegado
	constexpr const char* ASSET_SCENE = "ASSET_SCENE";
	constexpr const char* ASSET_FOLDER = "ASSET_FOLDER"; // carpeta (se puede mover a otra)
	constexpr const char* ASSET_OTHER = "ASSET_OTHER";   // fichero de tipo desconocido (solo se mueve)

	// ImGui copia el payload byte a byte: struct simple, sin std::string
	struct AssetPayload
	{
		UID uid = INVALID_UID;
		char path[512] = {};
	};

	inline AssetPayload MakeAssetPayload(UID uid, const std::string& path)
	{
		AssetPayload payload;
		payload.uid = uid;
		const size_t length = std::min(path.size(), sizeof(payload.path) - 1);
		std::memcpy(payload.path, path.data(), length);
		payload.path[length] = '\0';
		return payload;
	}

	inline AssetPayload ReadAssetPayload(const void* data, int size)
	{
		AssetPayload payload;
		if (data != nullptr && size == static_cast<int>(sizeof(AssetPayload)))
		{
			std::memcpy(&payload, data, sizeof(AssetPayload));
			payload.path[sizeof(payload.path) - 1] = '\0';
		}
		return payload;
	}
}
