#ifndef __USER_API_H__
#define __USER_API_H__

extern int gethid(unsigned int *hid);
extern int write(const char *buf, unsigned int count);
extern int read(char *buf, unsigned int count);
extern int printf(const char *fmt, ...);
extern int scanf(const char *fmt, ...);

#endif // __USER_API_H__
