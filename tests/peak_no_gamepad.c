/* Peak built with PEAK_NO_GAMEPAD never opens joystick devices or synthesizes clicks. */
static int tracked_open(const char *path, int flags, ...);
#define open tracked_open
#define PEAK_NO_GAMEPAD
#include "../vendor/godstack/Peak/peak.c"
#undef open
/* Checks call the code under test inside assert(): keep them in every build mode. */
#undef NDEBUG
#include <assert.h>

static int opens;

static int
tracked_open(const char *path, int flags, ...)
{
	(void)path;
	(void)flags;
	opens++;
	errno = ENOENT;
	return -1;
}

int
main(void)
{
	PeakEvent ev, before;

	memset(&ev, 0x5a, sizeof ev);
	memcpy(&before, &ev, sizeof ev);
	for (int i = 0; i < 32; i++)
		assert(!peak_linux_gamepad_poll(&ev));
	assert(!opens); /* No joystick devices are opened, even for polling. */
	assert(!memcmp(&ev, &before, sizeof ev)); /* No synthetic (0,0) click. */
	puts("Peak joystick-disabled tests passed");
	return 0;
}
