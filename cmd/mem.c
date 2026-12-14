/* Memory, disk cache and kernel table usage. */
#include <libc.h>

int main(void)
{
	struct minfo m;

	if (getmem(&m) < 0) {
		perror("mem");
		return 1;
	}
	printf("total     %5u KB\n", m.total);
	printf("kernel    %5u KB\n", m.kernel);
	printf("cache     %5u KB   %u buffers, %u in use, %u to be written\n",
	       m.cache, m.bufs, m.valid, m.dirty);
	printf("processes %5u KB\n", m.total - m.kernel - m.cache - m.free);
	printf("free      %5u KB   largest piece %u KB\n\n", m.free, m.largest);
	printf("processes   %3u of %u\n", m.procs, m.nproc);
	printf("programs    %3u of %u\n", m.texts, m.ntext);
	printf("open files  %3u of %u\n", m.files, m.nfile);
	printf("inodes      %3u of %u\n", m.inodes, m.ninode);
	printf("context switches %lu\n", m.nswitch);
	return 0;
}
