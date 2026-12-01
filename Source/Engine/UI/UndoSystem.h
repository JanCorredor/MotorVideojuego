#pragma once

#include <glm/vec3.hpp>
#include <cstdint>
#include <string>
#include <vector>

class GameObject;

// Deshacer / Rehacer del editor (Ctrl+Z / Ctrl+Y). Dos tipos de entrada:
//  - Copia: la escena en JSON ANTES de un cambio estructural (crear, borrar, reparentar, componentes...).
//    Al deshacer, el estado actual pasa a Rehacer y se restaura la copia (los UID y la selección se conservan).
//  - Transform: posición / rotación / escala antes y después (gizmo, Transform del Inspector). Barata.
// En Play no se registra nada: Stop ya devuelve la escena a como estaba.
class UndoSystem
{
public:
	static constexpr size_t MAX_ENTRIES = 100;

	// Copia de la escena justo ANTES de modificarla
	void RecordSnapshot(const std::string& name);

	// Edición continua de un widget (arrastrar, escribir): la copia se toma al empezar y solo se guarda si al
	// terminar cambió algo
	void BeginEdit(const std::string& name);
	void EndEdit(bool edited);

	// Transform: Begin al empezar a arrastrar, End al soltar. Si nada cambió no se guarda
	void BeginTransform(const std::vector<GameObject*>& objects, const std::string& name);
	void EndTransform();
	bool IsRecordingTransform() const { return recordingTransform; }

	bool CanUndo() const;
	bool CanRedo() const;
	const std::string& GetUndoName() const;
	const std::string& GetRedoName() const;

	void Undo();
	void Redo();
	void Clear();

private:
	struct TransformState
	{
		uint64_t uid = 0;
		glm::vec3 position = glm::vec3(0.0f);
		glm::vec3 rotation = glm::vec3(0.0f);
		glm::vec3 scale = glm::vec3(1.0f);
	};

	enum class Kind { Snapshot, Transform };

	struct Entry
	{
		Kind kind = Kind::Snapshot;
		std::string name;
		// Copia
		std::string sceneText;
		std::vector<uint64_t> selection;
		uint64_t active = 0;
		// Transform
		std::vector<TransformState> before;
		std::vector<TransformState> after;
	};

	static std::vector<TransformState> CaptureTransforms(const std::vector<uint64_t>& uids);
	static void ApplyTransforms(const std::vector<TransformState>& states);
	static Entry CaptureSnapshot(const std::string& name);
	static void RestoreSnapshot(const Entry& entry);
	bool IsBlocked() const;
	void Push(Entry&& entry);
	void CancelPending();

	std::vector<Entry> undoStack;
	std::vector<Entry> redoStack;

	bool recordingTransform = false;
	Entry pendingTransform;
	bool editPending = false;
	Entry pendingEdit;
};
