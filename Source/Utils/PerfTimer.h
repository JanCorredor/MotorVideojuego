#pragma once
#include <SDL3\SDL_timer.h>

class PerfTimer
{
public:

	PerfTimer();

	void Start();
	double ReadMs() const;

private:
	Uint64 startTime;
	Uint64 frequency;
};