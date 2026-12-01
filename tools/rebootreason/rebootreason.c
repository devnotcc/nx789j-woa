/* One-shot reboot with a reason, straight to the kernel (no init, so NO "boot-recovery" BCB in misc).
   Usage (root): rebootreason recovery      -- syncs first. */
#include <linux/reboot.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdio.h>
int main(int argc, char **argv) {
  if (argc != 2) { fprintf(stderr, "usage: %s <reason>\n", argv[0]); return 2; }
  sync(); sync();
  long r = syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART2, argv[1]);
  perror("reboot"); return (int)r;
}
