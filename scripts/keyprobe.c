#define _GNU_SOURCE
#include <stdio.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static long long now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

int main(int argc, char **argv)
{
	long long t_start = now(), t_key = 0;
	struct termios tio;
	unsigned char c = 0;
	char tmp[4096];
	FILE *f;

	if (argc < 2)
		return 2;
	tcgetattr(0, &tio);
	cfmakeraw(&tio);
	tcsetattr(0, TCSANOW, &tio);
	if (write(1, "ready> ", 7) != 7)
		return 3;
	if (read(0, &c, 1) == 1)
		t_key = now();
	snprintf(tmp, sizeof tmp, "%s.tmp", argv[1]);
	f = fopen(tmp, "w");
	if (!f)
		return 4;
	fprintf(f, "%lld %lld %d\n", t_start, t_key, c);
	fclose(f);
	rename(tmp, argv[1]);
	return 0;
}
