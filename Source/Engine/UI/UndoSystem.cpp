#include "UndoSystem.h"
#include "../Engine.h"
#include "../Scene/Scene.h"
#include "../Scene/GameObjects/GameObject.h"
#include "../Scene/GameObjects/Components/TransformComponent.h"
#include "../../Utils/Log.h"
#include "../../Utils/PerfTimer.h"

#ifdef _DEBUG
#include <tracy/Tracy.hpp>
#endif

namespace
{
	const std::string EMPTY_NAME;
}

std::vector<UndoSystem::TransformState> UndoSystem::CaptureTransforms(const std::vector<uint64_t>& uids)
{
	std::vector<TransformState> states;
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return states;

	for (uint64_t uid : uids)
	{
		GameObject* object = scene->FindByUID(uid);
		const TransformComponent* transform = object ? object->GetComponent<TransformComponent>() : nullptr;
		if (transform == nullptr) continue;
		TransformState state;
		state.uid = uid;
		state.position = transform->GetPosition();
		state.rotation = transform->GetRotation();
		state.scale = transform->GetScale();
		states.push_back(state);
	}
	return states;
}

void UndoSystem::ApplyTransforms(const std::vector<TransformState>& states)
{
	Scene* scene = Engine::GetInstance().scene.get();
	if (scene == nullptr) return;

	for (const TransformState& state : states)
	{
		GameObject* object = scene->FindByUID(state.uid);
		TransformComponent* transform = object ? object->GetComponent<TransformComponent>() : nullptr;
		if (transform == nullptr) continue;
		transform->SetPosition(state.position);
		transform->SetRotation(state.rotation);
		transform->SetScale(state.scale);
		scene->MarkSpacePartitioningDirty(object);
	}
	scene->MarkSceneDirty();
}

UndoSystem::Entry UndoSystem::CaptureSnapshot(const std::string& name)
{
#ifdef _DEBUG
	ZoneScopedN("Undo snapshot");
#endif
	PerfTimer timer;
	Entry entry;
	entry.kind = Kind::Snapshot;
	entry.name = name;
	if (Scene* scene = Engine::GetInstance().scene.get())
	{
		entry.sceneText = scene->SerializeToString();
		entry.selection = scene->GetSelectionUIDs();
		entry.active = scene->GetSelected() ? static_cast<uint64_t>(scene->GetSelected()->GetUUID()) : 0;
	}
	lastCaptureMs = timer.ReadMs();
	return entry;
}

void UndoSystem::RestoreSnapshot(const Entry& entry)
{
	if (Scene* scene = Engine::GetInstance().scene.get())
	{
		scene->RequestRestoreSnapshot(entry.sceneText, entry.selection, entry.active);
	}
}

bool UndoSystem::IsBlocked() const
{
	const Scene* scene = Engine::GetInstance().scene.get();
	// En Play (y en pausa) no se registra: Stop devuelve la escena a como estaba
	return scene == nullptr || !Engine::GetInstance().IsStopped() || scene->HasPendingSceneChange();
}

void UndoSystem::Push(Entry&& entry)
{
	if (entry.kind == Kind::Snapshot && entry.sceneText.empty()) return; // la copia falló
	// dump() deja hasta media copia de capacidad sobrante: con muchas copias guardadas se nota
	entry.sceneText.shrink_to_fit();
	undoStack.push_back(std::move(entry));
	redoStack.clear();
	TrimHistory(undoStack);
	PlotSnapshotBytes();
}

void UndoSystem::TrimHistory(const std::vector<Entry>& grown)
{
	// Lo más prescindible es lo más antiguo de Deshacer; el principio de Rehacer es el estado en el que estaba el
	// usuario antes de deshacer, así que va después. Las entradas Transform se quitan en orden aunque no liberen
	// bytes: el historial es lineal y no se puede saltar una del medio
	size_t bytes = GetSnapshotBytes();
	const size_t minUndo = (&grown == &undoStack) ? 1 : 0;
	const size_t minRedo = (&grown == &redoStack) ? 1 : 0;

	// Se cuentan primero y se borran de una vez: erase del principio, entrada a entrada, movería el resto cada vez
	size_t dropUndo = 0;
	while (undoStack.size() - dropUndo > minUndo && (undoStack.size() - dropUndo > MAX_ENTRIES || bytes > MAX_SNAPSHOT_BYTES))
	{
		bytes -= undoStack[dropUndo++].sceneText.capacity();
	}
	size_t dropRedo = 0;
	while (redoStack.size() - dropRedo > minRedo && (redoStack.size() - dropRedo > MAX_ENTRIES || bytes > MAX_SNAPSHOT_BYTES))
	{
		bytes -= redoStack[dropRedo++].sceneText.capacity();
	}
	if (dropUndo > 0) undoStack.erase(undoStack.begin(), undoStack.begin() + dropUndo);
	if (dropRedo > 0) redoStack.erase(redoStack.begin(), redoStack.begin() + dropRedo);
}

size_t UndoSystem::GetSnapshotBytes() const
{
	size_t bytes = 0;
	for (const Entry& entry : undoStack) bytes += entry.sceneText.capacity();
	for (const Entry& entry : redoStack) bytes += entry.sceneText.capacity();
	return bytes;
}

void UndoSystem::PlotSnapshotBytes() const
{
#ifdef _DEBUG
	TracyPlot("Undo MB", (double)GetSnapshotBytes() / (1024.0 * 1024.0));
#endif
}

void UndoSystem::CancelPending()
{
	if (recordingTransform) EndTransform();
	editPending = false;
	pendingEdit = Entry();
}

void UndoSystem::RecordSnapshot(const std::string& name)
{
	if (IsBlocked()) return;
	Push(CaptureSnapshot(name));
}

void UndoSystem::BeginEdit(const std::string& name)
{
	if (IsBlocked()) return;
	pendingEdit = CaptureSnapshot(name);
	editPending = true;
}

void UndoSystem::EndEdit(bool edited)
{
	if (!editPending) return;
	editPending = false;
	if (edited && !IsBlocked()) Push(std::move(pendingEdit));
	pendingEdit = Entry();
}

void UndoSystem::BeginTransform(const std::vector<GameObject*>& objects, const std::string& name)
{
	if (IsBlocked() || recordingTransform) return;

	std::vector<uint64_t> uids;
	for (const GameObject* object : objects)
	{
		if (object) uids.push_back(static_cast<uint64_t>(object->GetUUID()));
	}
	if (uids.empty()) return;

	pendingTransform = Entry();
	pendingTransform.kind = Kind::Transform;
	pendingTransform.name = name;
	pendingTransform.before = CaptureTransforms(uids);
	recordingTransform = true;
}

void UndoSystem::EndTransform()
{
	if (!recordingTransform) return;
	recordingTransform = false;

	std::vector<uint64_t> uids;
	for (const TransformState& state : pendingTransform.before) uids.push_back(state.uid);
	pendingTransform.after = CaptureTransforms(uids);

	bool changed = pendingTransform.after.size() != pendingTransform.before.size();
	for (size_t i = 0; !changed && i < pendingTransform.before.size(); ++i)
	{
		const TransformState& a = pendingTransform.before[i];
		const TransformState& b = pendingTransform.after[i];
		changed = a.position != b.position || a.rotation != b.rotation || a.scale != b.scale;
	}
	if (changed && !IsBlocked()) Push(std::move(pendingTransform));
	pendingTransform = Entry();
}

bool UndoSystem::CanUndo() const
{
	return !undoStack.empty() && !IsBlocked();
}

bool UndoSystem::CanRedo() const
{
	return !redoStack.empty() && !IsBlocked();
}

const std::string& UndoSystem::GetUndoName() const
{
	return undoStack.empty() ? EMPTY_NAME : undoStack.back().name;
}

const std::string& UndoSystem::GetRedoName() const
{
	return redoStack.empty() ? EMPTY_NAME : redoStack.back().name;
}

void UndoSystem::Undo()
{
	if (!CanUndo()) return;
	CancelPending();
	if (undoStack.empty()) return;

	Entry entry = std::move(undoStack.back());
	undoStack.pop_back();

	if (entry.kind == Kind::Transform)
	{
		ApplyTransforms(entry.before);
		redoStack.push_back(std::move(entry));
	}
	else
	{
		// El estado actual pasa a Rehacer
		Entry current = CaptureSnapshot(entry.name);
		current.sceneText.shrink_to_fit();
		RestoreSnapshot(entry);
		redoStack.push_back(std::move(current));
	}
	TrimHistory(redoStack);
	PlotSnapshotBytes();
	LOG("[Editor] Deshacer: %s", redoStack.back().name.c_str());
}

void UndoSystem::Redo()
{
	if (!CanRedo()) return;
	CancelPending();

	Entry entry = std::move(redoStack.back());
	redoStack.pop_back();

	if (entry.kind == Kind::Transform)
	{
		ApplyTransforms(entry.after);
		undoStack.push_back(std::move(entry));
	}
	else
	{
		Entry current = CaptureSnapshot(entry.name);
		current.sceneText.shrink_to_fit();
		RestoreSnapshot(entry);
		undoStack.push_back(std::move(current));
	}
	TrimHistory(undoStack);
	PlotSnapshotBytes();
	LOG("[Editor] Rehacer: %s", undoStack.back().name.c_str());
}

void UndoSystem::Clear()
{
	undoStack.clear();
	redoStack.clear();
	recordingTransform = false;
	pendingTransform = Entry();
	editPending = false;
	pendingEdit = Entry();
	PlotSnapshotBytes();
}
