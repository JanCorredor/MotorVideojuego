#pragma once

#include <string>

class Module
{
public:

	Module() : active(false)
	{
	}

	// Virtual porque los módulos se guardan como punteros a Module
	virtual ~Module() = default;

	void Init()
	{
		active = true;
	}

	// Al arrancar, antes de que el render esté listo
	virtual bool Awake()
	{
		return true;
	}

	// Antes del primer frame
	virtual bool Start()
	{
		return true;
	}

	// Cada frame, en este orden: PreUpdate, Update y PostUpdate
	virtual bool PreUpdate()
	{
		return true;
	}

	virtual bool Update(float dt)
	{
		return true;
	}

	virtual bool PostUpdate()
	{
		return true;
	}

	// Al cerrar, en orden inverso
	virtual bool CleanUp()
	{
		return true;
	}

public:

	std::string name;
	bool active;

};