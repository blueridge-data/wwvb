#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>
#include <unistd.h>
#include <errno.h>

#define SOCK_MAGIC 0x534f434b

static const char *socket_path = "/run/chrony.wwvb.sock";

static const char *time_path =
	"/sys/bus/platform/devices/wwvb-receiver/estimated_time";

static const char *state_path =
	"/sys/bus/platform/devices/wwvb-receiver/reference_state";

struct wwvb_sample {
	struct timespec reference;
	struct timespec system;
	double offset;
};

struct sock_sample {
	struct timeval tv;
	double offset;
	int pulse;
	int leap;
	int _pad;
	int magic;
};

static int create_socket(void)
{
	int fd;

	fd = socket(AF_UNIX, SOCK_DGRAM, 0);

	if (fd < 0) {
		perror("socket");
		return -1;
	}

	return fd;
}

static bool send_sample(int fd, const struct wwvb_sample *sample)
{
	struct sockaddr_un addr = { 0 };
	struct sock_sample msg = { 0 };

	ssize_t sent;

	addr.sun_family = AF_UNIX;

	if (strlen(socket_path) >= sizeof(addr.sun_path)) {
		fprintf(stderr, "Socket path too long\n");
		return false;
	}

	strcpy(addr.sun_path, socket_path);

	msg.tv.tv_sec = sample->system.tv_sec;
	msg.tv.tv_usec = sample->system.tv_nsec / 1000;

	msg.offset = sample->offset + (sample->system.tv_nsec % 1000) / 1e9;

	msg.pulse = 0;
	msg.leap = 0;
	msg.magic = SOCK_MAGIC;

	sent = sendto(fd, &msg, sizeof(msg), MSG_DONTWAIT,
		      (struct sockaddr *)&addr, sizeof(addr));

	if (sent < 0) {
		perror("sendto");
		return false;
	}

	return sent == (ssize_t)sizeof(msg);
}

static bool read_attribute(const char *path, char *buf, size_t size)
{
	FILE *fp = fopen(path, "r");

	if (!fp)
		return false;

	bool success = fgets(buf, size, fp) != NULL;

	fclose(fp);

	if (success)
		buf[strcspn(buf, "\r\n")] = '\0';

	return success;
}

static bool reference_tracking(void)
{
	char buf[32];

	if (!read_attribute(state_path, buf, sizeof(buf)))
		return false;

	return strcmp(buf, "tracking") == 0;
}

static bool parse_time(const char *buf, struct timespec *ts)
{
	struct tm tm = { 0 };
	long nsec;
	char *end;

	end = strptime(buf, "%Y-%m-%dT%H:%M:%S", &tm);

	if (!end || *end != '.')
		return false;

	end++;

	if (strspn(end, "0123456789") != 9)
		return false;

	nsec = strtol(end, &end, 10);

	if (strcmp(end, "Z") != 0)
		return false;

	if (nsec < 0 || nsec >= 1000000000L)
		return false;

	ts->tv_sec = timegm(&tm);
	ts->tv_nsec = nsec;

	return true;
}

static int64_t timespec_to_ns(struct timespec ts)
{
	return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static struct timespec ns_to_timespec(int64_t ns)
{
	struct timespec ts;

	ts.tv_sec = ns / 1000000000LL;
	ts.tv_nsec = ns % 1000000000LL;

	if (ts.tv_nsec < 0) {
		ts.tv_sec--;
		ts.tv_nsec += 1000000000L;
	}

	return ts;
}

static bool read_sample(struct wwvb_sample *sample)
{
	struct timespec before;
	struct timespec after;

	int64_t before_ns;
	int64_t after_ns;
	int64_t midpoint_ns;

	char buf[64];

	if (!reference_tracking())
		return false;

	if (clock_gettime(CLOCK_REALTIME, &before) != 0)
		return false;

	if (!read_attribute(time_path, buf, sizeof(buf)))
		return false;

	if (clock_gettime(CLOCK_REALTIME, &after) != 0)
		return false;

	if (!reference_tracking())
		return false;

	if (!parse_time(buf, &sample->reference))
		return false;

	before_ns = timespec_to_ns(before);
	after_ns = timespec_to_ns(after);

	/* Reject excessively slow reads or backward clock steps. */
	if (after_ns < before_ns || after_ns - before_ns > 10000000LL)
		return false;

	midpoint_ns = before_ns + (after_ns - before_ns) / 2;

	sample->system = ns_to_timespec(midpoint_ns);

	sample->offset =
		(double)(timespec_to_ns(sample->reference) - midpoint_ns) / 1e9;

	return true;
}

int main(void)
{
	struct wwvb_sample sample;

	int fd = create_socket();

	if (fd < 0)
		return EXIT_FAILURE;

	const struct timespec interval = { .tv_sec = 1, .tv_nsec = 0 };

	while (true) {
		if (read_sample(&sample)) {
			bool sent = send_sample(fd, &sample);

			printf("WWVB=%lld.%09ld system=%lld.%09ld offset=%+.9f sec chrony=%s\n",
			       (long long)sample.reference.tv_sec,
			       sample.reference.tv_nsec,
			       (long long)sample.system.tv_sec,
			       sample.system.tv_nsec, sample.offset,
			       sent ? "sent" : "failed");

		} else {
			printf("WWVB reference unavailable\n");
		}

		fflush(stdout);

		nanosleep(&interval, NULL);
	}

	close(fd);

	return EXIT_SUCCESS;
}
