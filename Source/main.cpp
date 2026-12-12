#include <cstdlib>
#include "Engine/Engine.h"
#include "Utils/Log.h"

int main(int argc, char* argv[]) {

	LOG("Engine starting ...");

	Engine::EngineState state = Engine::EngineState::CREATE;
	int result = EXIT_FAILURE;

	while (state != Engine::EngineState::EXIT)
	{
		switch (state)
		{
			// Crear el motor -------------------------------------------------
		case Engine::EngineState::CREATE:
			LOG("CREATION PHASE ===============================");
			state = Engine::EngineState::AWAKE;

			break;

			// Awake de todos los módulos -------------------------------------
		case Engine::EngineState::AWAKE:
			LOG("AWAKE PHASE ===============================");
			if (Engine::GetInstance().Awake() == true)
				state = Engine::EngineState::START;
			else
			{
				LOG_ERROR("[Engine] Fallo en la fase AWAKE de los módulos");
				state = Engine::EngineState::FAIL;
			}

			break;

			// Start de todos los módulos antes del primer frame ---------------
		case Engine::EngineState::START:
			LOG("START PHASE ===============================");
			if (Engine::GetInstance().Start() == true)
			{
				state = Engine::EngineState::LOOP;
				LOG("UPDATE PHASE ===============================");
			}
			else
			{
				LOG_ERROR("[Engine] Fallo en la fase START de los módulos");
				state = Engine::EngineState::FAIL;
			}
			break;

			// Bucle principal hasta que se pide salir -------------------------
		case Engine::EngineState::LOOP:
			if (Engine::GetInstance().Update() == false)
				state = Engine::EngineState::CLEAN;
			break;

			// Liberar todo ----------------------------------------------------
		case Engine::EngineState::CLEAN:
			LOG("CLEANUP PHASE ===============================");
			if (Engine::GetInstance().CleanUp() == true)
			{
				result = EXIT_SUCCESS;
				state = Engine::EngineState::EXIT;
			}
			else
			{
				LOG_ERROR("[Engine] Fallo en la fase CLEANUP de los módulos");
				state = Engine::EngineState::FAIL;
			}

			break;

			// Salida con errores ----------------------------------------------
		case Engine::EngineState::FAIL:
			LOG_ERROR("[Engine] El motor ha finalizado con errores críticos.");
			result = EXIT_FAILURE;
			state = Engine::EngineState::EXIT;
			break;
		}
	}

	LOG("Closing Engine ===============================");

	return result;
}
