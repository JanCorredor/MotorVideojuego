#pragma once

#include <cstdint>
#include <string>

// Identificador unico de un recurso (64 bits aleatorios). 0 = "ninguno".
using UID = uint64_t;
constexpr UID INVALID_UID = 0;

enum class ResourceType
{
	Unknown = 0,
	Texture,
	Mesh,
	Model,
	Scene
};

const char* ResourceTypeToString(ResourceType type);
ResourceType ResourceTypeFromString(const std::string& text);

// Genera un UID aleatorio nuevo (nunca devuelve 0 ni los UID reservados de las primitivas)
UID GenerateUID();

// Ruta en Library del fichero propio de un recurso. Ej: (Mesh, 123) -> "Library/Meshes/123.mesh"
std::string GetLibraryPathFor(ResourceType type, UID uid);

// Base de todo lo que se carga desde Library (texturas, mallas, modelos). Lleva su propio conteo
// de referencias: se carga al pedirse (Request) y queda listo para descargarse al volver a 0 (Unrequest).
class Resource
{
	friend class ResourceManager;

public:
	Resource(UID uid, ResourceType type) : uid(uid), type(type) {}
	virtual ~Resource() = default;

	// Los recursos se gestionan siempre por puntero desde el ResourceManager: no se copian
	Resource(const Resource&) = delete;
	Resource& operator=(const Resource&) = delete;

	UID GetUID() const { return uid; }
	ResourceType GetType() const { return type; }
	const char* GetTypeName() const { return ResourceTypeToString(type); }

	const std::string& GetName() const { return name; }
	const std::string& GetAssetPath() const { return assetPath; }     // fichero original en Assets/
	const std::string& GetLibraryPath() const { return libraryPath; } // fichero propio en Library/

	unsigned int GetReferenceCount() const { return referenceCount; }
	bool HasReferences() const { return referenceCount > 0; }
	bool IsLoaded() const { return loaded; }
	bool IsBuiltIn() const { return builtIn; } // recursos internos del motor (Cube, Sphere...)

	// Memoria aproximada que ocupa el recurso cargado (para mostrarla en el editor)
	virtual size_t GetMemoryUsage() const { return 0; }

protected:
	// Implementadas por cada tipo de recurso
	virtual bool LoadInMemory() = 0;
	virtual void UnloadFromMemory() = 0;

	UID uid = INVALID_UID;
	ResourceType type = ResourceType::Unknown;
	std::string name;
	std::string assetPath;
	std::string libraryPath;

	bool builtIn = false;

private:
	// Control de referencias y ciclo de carga del propio recurso. Solo los llama el ResourceManager,
	// que apunta lo que hay que descargar; el resto del motor usa RequestResource / ReleaseResource
	void Request();
	bool Unrequest();      // devuelve true si referenceCount ha llegado a 0
	bool UnloadIfUnused(); // descarga solo si referenceCount == 0; devuelve true si se descargo
	bool ForceUnload();    // descarga incondicionalmente (p.ej. CleanUp); devuelve true si se descargo
	void Reload();         // si estaba cargado, descarga y vuelve a cargar

	unsigned int referenceCount = 0;
	bool loaded = false;
};
