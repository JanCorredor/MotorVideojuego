// Dibuja BrandLogo en un .ico con varios tamaños; CMake lo ejecuta al compilar y el motor lo incrusta como icono.
// Uso: BrandIcon <salida.ico>
#include "BrandLogo.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <vector>

namespace
{
	// Se dibuja a 4x y se reduce: así el borde queda suavizado sin el antialiasing de ImGui, que necesita su textura
	constexpr int SUPERSAMPLE = 4;
	constexpr int ICON_SIZES[] = { 256, 128, 64, 48, 32, 24, 16 };

	struct Pixel { float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f; }; // color premultiplicado por alfa

	float Edge(const ImVec2& a, const ImVec2& b, float x, float y)
	{
		return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
	}

	// Un píxel justo sobre el lado que comparten dos triángulos se pinta solo en uno: sin dobles mezclas en los halos
	bool Covers(float weight, const ImVec2& a, const ImVec2& b)
	{
		return weight > 0.0f || (weight == 0.0f && (b.y > a.y || (b.y == a.y && b.x < a.x)));
	}

	Pixel Unpack(ImU32 color)
	{
		const float a = ((color >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
		return { ((color >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f * a, ((color >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f * a,
			((color >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f * a, a };
	}

	// Mezcla un triángulo de ImGui sobre el lienzo con el color interpolado de sus vértices (la UV se ignora: el logo no usa texturas)
	void FillTriangle(std::vector<Pixel>& canvas, int side, ImDrawVert v0, ImDrawVert v1, ImDrawVert v2)
	{
		float area = Edge(v0.pos, v1.pos, v2.pos.x, v2.pos.y);
		if (area == 0.0f) return;
		if (area < 0.0f) { std::swap(v1, v2); area = -area; }
		const Pixel c0 = Unpack(v0.col), c1 = Unpack(v1.col), c2 = Unpack(v2.col);

		const int minX = (std::max)(0, static_cast<int>(std::floor((std::min)({ v0.pos.x, v1.pos.x, v2.pos.x }))));
		const int minY = (std::max)(0, static_cast<int>(std::floor((std::min)({ v0.pos.y, v1.pos.y, v2.pos.y }))));
		const int maxX = (std::min)(side - 1, static_cast<int>(std::ceil((std::max)({ v0.pos.x, v1.pos.x, v2.pos.x }))));
		const int maxY = (std::min)(side - 1, static_cast<int>(std::ceil((std::max)({ v0.pos.y, v1.pos.y, v2.pos.y }))));
		for (int y = minY; y <= maxY; ++y)
		{
			for (int x = minX; x <= maxX; ++x)
			{
				const float px = x + 0.5f, py = y + 0.5f;
				const float w0 = Edge(v1.pos, v2.pos, px, py), w1 = Edge(v2.pos, v0.pos, px, py), w2 = Edge(v0.pos, v1.pos, px, py);
				if (!Covers(w0, v1.pos, v2.pos) || !Covers(w1, v2.pos, v0.pos) || !Covers(w2, v0.pos, v1.pos)) continue;

				const float l0 = w0 / area, l1 = w1 / area, l2 = w2 / area;
				const Pixel src = { c0.r * l0 + c1.r * l1 + c2.r * l2, c0.g * l0 + c1.g * l1 + c2.g * l2,
					c0.b * l0 + c1.b * l1 + c2.b * l2, c0.a * l0 + c1.a * l1 + c2.a * l2 };
				Pixel& dst = canvas[y * side + x];
				const float keep = 1.0f - src.a;
				dst = { src.r + dst.r * keep, src.g + dst.g * keep, src.b + dst.b * keep, src.a + dst.a * keep };
			}
		}
	}

	// Devuelve el logo de size x size en BGRA con las filas de abajo arriba, como las guarda un .ico
	std::vector<uint8_t> RenderLogo(int size)
	{
		const int side = size * SUPERSAMPLE;
		ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(side), static_cast<float>(side));
		ImGui::NewFrame();
		BrandLogo::Draw(ImGui::GetBackgroundDrawList(), ImVec2(side * 0.5f, side * 0.5f), static_cast<float>(side));
		ImGui::Render();

		std::vector<Pixel> canvas(static_cast<size_t>(side) * side);
		for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
		{
			for (const ImDrawCmd& cmd : list->CmdBuffer)
			{
				if (cmd.UserCallback) continue;
				const ImDrawVert* vertices = list->VtxBuffer.Data + cmd.VtxOffset;
				const ImDrawIdx* indices = list->IdxBuffer.Data + cmd.IdxOffset;
				for (unsigned int i = 0; i + 2 < cmd.ElemCount; i += 3)
					FillTriangle(canvas, side, vertices[indices[i]], vertices[indices[i + 1]], vertices[indices[i + 2]]);
			}
		}

		std::vector<uint8_t> bgra(static_cast<size_t>(size) * size * 4);
		for (int y = 0; y < size; ++y)
		{
			for (int x = 0; x < size; ++x)
			{
				Pixel sum;
				for (int sy = 0; sy < SUPERSAMPLE; ++sy)
				{
					for (int sx = 0; sx < SUPERSAMPLE; ++sx)
					{
						const Pixel& p = canvas[(y * SUPERSAMPLE + sy) * side + x * SUPERSAMPLE + sx];
						sum.r += p.r; sum.g += p.g; sum.b += p.b; sum.a += p.a;
					}
				}
				// Se pasa de premultiplicado a alfa normal, que es lo que espera el .ico
				const float alpha = sum.a / (SUPERSAMPLE * SUPERSAMPLE);
				const float unpremultiply = sum.a > 0.0f ? 1.0f / sum.a : 0.0f;
				auto toByte = [](float v) { return static_cast<uint8_t>(std::lround((std::min)(1.0f, (std::max)(0.0f, v)) * 255.0f)); };
				uint8_t* out = &bgra[((size - 1 - y) * size + x) * 4];
				out[0] = toByte(sum.b * unpremultiply);
				out[1] = toByte(sum.g * unpremultiply);
				out[2] = toByte(sum.r * unpremultiply);
				out[3] = toByte(alpha);
			}
		}
		return bgra;
	}

	void Put16(std::vector<uint8_t>& out, uint16_t value) { out.push_back(value & 0xFF); out.push_back(value >> 8); }
	void Put32(std::vector<uint8_t>& out, uint32_t value) { Put16(out, value & 0xFFFF); Put16(out, value >> 16); }

	// Imagen de un .ico: cabecera BITMAPINFOHEADER, píxeles de 32 bits y máscara de 1 bit (vacía: manda el alfa)
	std::vector<uint8_t> IconImage(int size, const std::vector<uint8_t>& bgra)
	{
		const uint32_t maskBytes = ((size + 31) / 32) * 4 * size;
		std::vector<uint8_t> image;
		Put32(image, 40);
		Put32(image, size);
		Put32(image, size * 2); // el alto cuenta los píxeles y la máscara
		Put16(image, 1);
		Put16(image, 32);
		Put32(image, 0);
		Put32(image, static_cast<uint32_t>(bgra.size()) + maskBytes);
		for (int i = 0; i < 4; ++i) Put32(image, 0);
		image.insert(image.end(), bgra.begin(), bgra.end());
		image.resize(image.size() + maskBytes, 0);
		return image;
	}
}

int main(int argc, char** argv)
{
	if (argc != 2)
	{
		std::fprintf(stderr, "Uso: BrandIcon <salida.ico>\n");
		return 1;
	}

	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.LogFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures; // nadie sube la textura de fuentes: no hace falta para el logo
	ImGuiStyle& style = ImGui::GetStyle();
	style.AntiAliasedLines = style.AntiAliasedLinesUseTex = style.AntiAliasedFill = false;

	std::vector<std::vector<uint8_t>> images;
	for (int size : ICON_SIZES) images.push_back(IconImage(size, RenderLogo(size)));
	ImGui::DestroyContext();

	// Cabecera ICONDIR y una entrada de 16 bytes por tamaño; un ancho de 256 se escribe como 0
	std::vector<uint8_t> file;
	Put16(file, 0);
	Put16(file, 1);
	Put16(file, static_cast<uint16_t>(images.size()));
	uint32_t offset = 6 + 16 * static_cast<uint32_t>(images.size());
	for (size_t i = 0; i < images.size(); ++i)
	{
		const uint8_t side = static_cast<uint8_t>(ICON_SIZES[i] & 0xFF);
		file.push_back(side);
		file.push_back(side);
		file.push_back(0);
		file.push_back(0);
		Put16(file, 1);
		Put16(file, 32);
		Put32(file, static_cast<uint32_t>(images[i].size()));
		Put32(file, offset);
		offset += static_cast<uint32_t>(images[i].size());
	}
	for (const std::vector<uint8_t>& image : images) file.insert(file.end(), image.begin(), image.end());

	std::ofstream out(argv[1], std::ios::binary);
	out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
	if (!out)
	{
		std::fprintf(stderr, "BrandIcon: no se pudo escribir %s\n", argv[1]);
		return 1;
	}
	return 0;
}
