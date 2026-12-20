/* Atomically writes the Moonlight pairing PIN to /run/rm10-screen/ml-pin (0640 rm10-screen:kvmd). */
#include "mlpin.h"

#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "logic.h"

#ifndef ML_PIN_FILE
#define ML_PIN_FILE "/run/rm10-screen/ml-pin"
#endif
#ifndef ML_PIN_TMP
#define ML_PIN_TMP "/run/rm10-screen/.ml-pin.XXXXXX"
#endif

bool mlpin_submit(unsigned seq, const char *id, const char *pin)
{
	char buf[96], tmp[] = ML_PIN_TMP;
	struct group *gr;
	ssize_t n, w;
	int fd;
	bool ok = false;

	if (!ml_pin_format(buf, sizeof(buf), seq, id, pin))
		return false;
	n = (ssize_t)strlen(buf);
	fd = mkstemp(tmp);
	if (fd < 0) {
		memset(buf, 0, sizeof(buf));
		return false;
	}
	gr = getgrnam("kvmd");
	if (gr && fchown(fd, (uid_t)-1, gr->gr_gid) != 0)
		goto out;
	if (fchmod(fd, 0640) != 0)
		goto out;
	w = write(fd, buf, (size_t)n);
	if (w != n)
		goto out;
	if (close(fd) != 0) {
		fd = -1;
		goto out;
	}
	fd = -1;
	if (rename(tmp, ML_PIN_FILE) != 0)
		goto out;
	ok = true;
out:
	memset(buf, 0, sizeof(buf));
	if (fd >= 0)
		close(fd);
	if (!ok)
		unlink(tmp);
	return ok;
}

void mlpin_clear(void)
{
	unlink(ML_PIN_FILE);
}
