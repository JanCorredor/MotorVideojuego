// Ventana Console del editor
#include "ModuleUI.h"
#include "EditorIcons.h"
#include "../FileSystem/FileSystem.h"
#include "../../Utils/Log.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

#ifdef _DEBUG
	#include <tracy/Tracy.hpp>
#endif

namespace
{
	bool ContainsCaseInsensitive(const std::string& haystack, const std::string& needleLower)
	{
		if (needleLower.empty()) return true;
		if (needleLower.size() > haystack.size()) return false;
		auto it = std::search(
			haystack.begin(), haystack.end(),
			needleLower.begin(), needleLower.end(),
			[](unsigned char a, unsigned char b) { return std::tolower(a) == b; }
		);
		return it != haystack.end();
	}
}

void ModuleUI::DrawConsolePanel()
{
#ifdef _DEBUG
	ZoneScoped;
#endif

	if (!showConsole) return;

	if (!ImGui::Begin(EditorWindows::CONSOLE, &showConsole))
	{
		ImGui::End();
		return;
	}

	LogSystem& logSys = LogSystem::GetInstance();

	// 1. Barra de herramientas superior
	if (ImGui::Button(ICON_FA_TRASH_CAN " Clear"))
	{
		logSys.Clear();
		selectedLogIndex = -1;
		consoleFilterDirty = true;
	}
	ImGui::SameLine();

	if (ImGui::Checkbox("Collapse", &collapseLogs))
	{
		consoleFilterDirty = true;
	}
	ImGui::SameLine();
	ImGui::Checkbox("Auto-scroll", &autoScroll);
	ImGui::SameLine();

	// Filtro de búsqueda por texto
	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::InputTextWithHint("##ConsoleSearch", ICON_FA_MAGNIFYING_GLASS " Buscar...", consoleFilter, sizeof(consoleFilter)))
	{
		consoleFilterDirty = true;
	}
	if (consoleFilter[0] != '\0')
	{
		ImGui::SameLine();
		if (ImGui::SmallButton("x"))
		{
			consoleFilter[0] = '\0';
			consoleFilterDirty = true;
		}
	}

	ImGui::SameLine();
	ImGui::Spacing();
	ImGui::SameLine();

	// Filtros por Categoría con Contadores
	ImVec4 infoColor = showInfo ? EditorPalette::LEVEL_INFO : ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_Text, infoColor);
	std::string infoLabel = ICON_FA_CIRCLE_INFO " Info (" + std::to_string(logSys.GetInfoCount()) + ")";
	if (ImGui::SmallButton(infoLabel.c_str()))
	{
		showInfo = !showInfo;
		consoleFilterDirty = true;
	}
	ImGui::PopStyleColor();
	ImGui::SameLine();

	ImVec4 warnColor = showWarnings ? EditorPalette::LEVEL_WARNING : ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_Text, warnColor);
	std::string warnLabel = ICON_FA_TRIANGLE_EXCLAMATION " Warn (" + std::to_string(logSys.GetWarningCount()) + ")";
	if (ImGui::SmallButton(warnLabel.c_str()))
	{
		showWarnings = !showWarnings;
		consoleFilterDirty = true;
	}
	ImGui::PopStyleColor();
	ImGui::SameLine();

	ImVec4 errColor = showErrors ? EditorPalette::LEVEL_ERROR : ImVec4(0.5f, 0.5f, 0.5f, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_Text, errColor);
	std::string errLabel = ICON_FA_CIRCLE_XMARK " Error (" + std::to_string(logSys.GetErrorCount()) + ")";
	if (ImGui::SmallButton(errLabel.c_str()))
	{
		showErrors = !showErrors;
		consoleFilterDirty = true;
	}
	ImGui::PopStyleColor();

	ImGui::Separator();

	// 2. Reconstruir la caché de índices visibles solo si cambió la revisión del LogSystem o los filtros
	const uint64_t currentRev = logSys.GetRevision();
	if (currentRev != lastConsoleRevision || consoleFilterDirty)
	{
		if (currentRev != lastConsoleRevision && autoScroll)
		{
			scrollToBottom = true;
		}
		lastConsoleRevision = currentRev;
		consoleFilterDirty = false;

		consoleViewCache.clear();
		const std::string searchLower = FileSystem::ToLower(consoleFilter);

		std::string prevText;
		LogType prevType = LogType::Info;

		logSys.ForEach([&](int index, const LogEntry& entry)
		{
			if (entry.type == LogType::Info && !showInfo) return;
			if (entry.type == LogType::Warning && !showWarnings) return;
			if (entry.type == LogType::Error && !showErrors) return;
			if (!ContainsCaseInsensitive(entry.text, searchLower)) return;

			if (collapseLogs && !consoleViewCache.empty() && entry.type == prevType && entry.text == prevText)
			{
				consoleViewCache.back().collapsedCount++;
				return;
			}

			consoleViewCache.push_back({ index, 1 });
			prevText = entry.text;
			prevType = entry.type;
		});
	}

	// 3. Región de lista y panel de detalles inferior
	LogEntry selectedEntry;
	const bool hasSelectedEntry = (selectedLogIndex >= 0) && logSys.GetEntry(selectedLogIndex, selectedEntry);
	if (!hasSelectedEntry)
	{
		selectedLogIndex = -1;
	}

	float detailsHeight = hasSelectedEntry ? 95.0f : 0.0f;
	float listHeight = ImGui::GetContentRegionAvail().y - detailsHeight;
	if (detailsHeight > 0.0f) listHeight -= ImGui::GetStyle().ItemSpacing.y;

	ImGui::BeginChild("LogScrollRegion", ImVec2(0, listHeight), false, ImGuiWindowFlags_HorizontalScrollbar);

	// Clipper: solo se copia y se mide el texto de las filas visibles (todas miden lo mismo)
	LogEntry entry;
	ImGuiListClipper clipper;
	clipper.Begin((int)consoleViewCache.size());
	while (clipper.Step())
	{
		for (int viewIdx = clipper.DisplayStart; viewIdx < clipper.DisplayEnd; ++viewIdx)
		{
			const ConsoleDisplayItem& item = consoleViewCache[viewIdx];
			if (!logSys.GetEntry(item.logIndex, entry))
			{
				// La entrada ya no existe (log limpiado): se reserva su altura para no romper el clipper
				ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
				continue;
			}

			ImVec4 textColor;
			const char* typeTag = ICON_FA_CIRCLE_INFO;
			switch (entry.type)
			{
			case LogType::Info:
				textColor = EditorPalette::LEVEL_INFO;
				typeTag = ICON_FA_CIRCLE_INFO;
				break;
			case LogType::Warning:
				textColor = EditorPalette::LEVEL_WARNING;
				typeTag = ICON_FA_TRIANGLE_EXCLAMATION;
				break;
			case LogType::Error:
				textColor = EditorPalette::LEVEL_ERROR;
				typeTag = ICON_FA_CIRCLE_XMARK;
				break;
			}

			ImGui::PushID(item.logIndex);

			bool isSelected = (selectedLogIndex == item.logIndex);

			ImGui::TextDisabled("[%s]", entry.timestamp.c_str());
			ImGui::SameLine();

			ImGui::PushStyleColor(ImGuiCol_Text, textColor);
			ImGui::TextUnformatted(typeTag);
			ImGui::PopStyleColor();
			ImGui::SameLine();

			if (collapseLogs && item.collapsedCount > 1)
			{
				ImGui::TextColored(ImVec4(0.2f, 0.9f, 0.4f, 1.0f), "[x%d]", item.collapsedCount);
				ImGui::SameLine();
			}

			// Una sola línea por fila (altura uniforme para el clipper); el texto completo está en el panel de detalle
			const char* textBegin = entry.text.c_str();
			const char* textEnd = textBegin + strcspn(textBegin, "\r\n");
			const ImVec2 rowPos = ImGui::GetCursorScreenPos();
			if (ImGui::Selectable("##LogRow", isSelected))
			{
				selectedLogIndex = isSelected ? -1 : item.logIndex;
			}
			ImGui::SetCursorScreenPos(rowPos);
			ImGui::TextUnformatted(textBegin, textEnd);
			if (*textEnd != 0)
			{
				const int moreLines = (int)std::count(textEnd, textBegin + entry.text.size(), (char)10);
				ImGui::SameLine();
				if (moreLines > 0) ImGui::TextDisabled("[+%d lineas]", moreLines);
				else ImGui::TextDisabled("[...]");
			}

			ImGui::PopID();
		}
	}

	if (scrollToBottom || (autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()))
	{
		ImGui::SetScrollHereY(1.0f);
		scrollToBottom = false;
	}

	ImGui::EndChild();

	// 4. Panel inferior de detalle del mensaje seleccionado
	if (hasSelectedEntry)
	{
		ImGui::Separator();
		ImGui::BeginChild("LogDetailsRegion", ImVec2(0, detailsHeight), true);

		ImGui::TextDisabled("Detalle:");
		ImGui::SameLine();
		if (ImGui::SmallButton("Copiar Mensaje"))
		{
			std::string fullText = "[" + selectedEntry.timestamp + "] " + selectedEntry.text;
			if (!selectedEntry.file.empty()) fullText += " (" + selectedEntry.file + ":" + std::to_string(selectedEntry.line) + ")";
			ImGui::SetClipboardText(fullText.c_str());
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Cerrar Detalle"))
		{
			selectedLogIndex = -1;
		}

		if (!selectedEntry.file.empty())
		{
			ImGui::SameLine();
			ImGui::TextDisabled("| Origen: %s:%d", selectedEntry.file.c_str(), selectedEntry.line);
		}

		ImGui::TextWrapped("%s", selectedEntry.text.c_str());

		ImGui::EndChild();
	}

	ImGui::End();
}
