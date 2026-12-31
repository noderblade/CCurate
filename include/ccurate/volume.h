#ifndef CC_VOLUME_H
#define CC_VOLUME_H

/* Optional mount hint, never a source identity or proof of file contents.
 * Pass a resolved directory. 0 returns a lowercase UUID. 1 means unknown and
 * -1 means invalid arguments or an inaccessible root. Both leave out empty. */
int cc_volume_uuid(const char *root, char out[64]);

/* Same contract for an open directory. The caller retains the descriptor. */
int cc_volume_uuid_fd(int fd, char out[64]);

#endif
