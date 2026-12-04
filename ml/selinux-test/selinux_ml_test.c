/*
 * Bring-up test: does Android's libselinux agree with the kernel?
 * Runs the same check as init's property service for a few contexts.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <selinux/avc.h>
#include <selinux/selinux.h>

static void check(const char *scon, const char *tcon, const char *cls, const char *perm)
{
    struct av_decision avd;
    security_class_t c = string_to_security_class(cls);
    access_vector_t p = string_to_av_perm(c, perm);
    int r;

    memset(&avd, 0, sizeof(avd));
    r = security_compute_av_flags(scon, tcon, c, p, &avd);
    printf("  compute_av(%s -> %s, class %u perm 0x%x): rc=%d allowed=0x%x decided=0x%x flags=0x%x\n",
           scon, tcon, c, p, r, avd.allowed, avd.decided, avd.flags);
    errno = 0;
    r = selinux_check_access(scon, tcon, cls, perm, NULL);
    printf("  selinux_check_access: rc=%d errno=%d (%s)\n", r, errno, strerror(errno));
}

int main(void)
{
    struct statfs sf;
    struct statvfs sv;
    char *con = NULL;
    int a = statfs("/sys/fs/selinux", &sf);
    int b = statvfs("/sys/fs/selinux", &sv);
    printf("statfs=%d f_type=0x%lx statvfs=%d f_flag=0x%lx (ST_RDONLY=%d)\n", a,
           a ? 0UL : (unsigned long)sf.f_type, b, b ? 0UL : (unsigned long)sv.f_flag,
           b ? -1 : !!(sv.f_flag & ST_RDONLY));
    getcon(&con);
    printf("own context=%s\n", con ? con : "(none)");
    printf("is_selinux_enabled=%d\n", is_selinux_enabled());
    printf("security_getenforce=%d security_deny_unknown=%d policyvers=%d\n",
           security_getenforce(), security_deny_unknown(), security_policyvers());
    int st = selinux_status_open(0);
    printf("selinux_status_open=%d status_getenforce=%d status_policyload=%d status_deny_unknown=%d\n",
           st, selinux_status_getenforce(), selinux_status_policyload(), selinux_status_deny_unknown());
    check("u:r:init:s0", "u:object_r:init_mnt_ns_prop:s0", "property_service", "set");
    check("u:r:ueventd:s0", "u:object_r:cold_boot_done_prop:s0", "property_service", "set");
    check("u:r:shell:s0", "u:object_r:cold_boot_done_prop:s0", "property_service", "set");
    return 0;
}
