// SPDX-License-Identifier: GPL-2.0
/*
 * x60pf.c - SpacemiT X60 (K1) veri prefetcher'ini Linux'tan acip kapatmak.
 *
 * Prefetcher biti MSETUP CSR'inin (0x7c0) 5. biti (PFE). Bu CSR sadece M-mode'da
 * erisilebilir; Linux cekirdegi (root dahil) S-mode'da calistigi icin dogrudan
 * yazamaz. Bu modul, x60pf_opensbi.patch ile derlenmis OpenSBI'nin sundugu vendor
 * SBI uzantisini (EID 0x09000000 + mvendorid) her CPU'da cagirir.
 *
 * Kullanim (root):
 *   insmod x60pf.ko
 *   cat /proc/x60_pf            # her CPU icin MSETUP ve prefetcher durumu
 *   echo 0 > /proc/x60_pf       # tum CPU'larda kapat
 *   echo 1 > /proc/x60_pf       # tum CPU'larda ac
 *   echo "0 3" > /proc/x60_pf   # sadece CPU 3'te kapat
 *   chmod 666 /proc/x60_pf      # (istege bagli) ogrencinin sudo'suz yazabilmesi icin
 *   rmmod x60pf                 # modul cikarken prefetcher tum CPU'larda tekrar ACILIR
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/smp.h>
#include <linux/cpu.h>
#include <linux/uaccess.h>
#include <asm/sbi.h>

#define X60PF_EXT_BASE	0x09000000UL
#define X60PF_FID_GET	0
#define X60PF_FID_SET	1
#define MSETUP_PFE	(1UL << 5)

static unsigned long x60pf_eid;
static struct proc_dir_entry *x60pf_entry;

struct x60pf_call {
	int fid;
	unsigned long arg;
	long err;
	unsigned long val;
};

static void x60pf_do(void *p)
{
	struct x60pf_call *c = p;
	struct sbiret r = sbi_ecall(x60pf_eid, c->fid, c->arg, 0, 0, 0, 0, 0);

	c->err = r.error;
	c->val = r.value;
}

static int x60pf_set_all(int on, int only_cpu)
{
	int cpu, ret = 0;

	cpus_read_lock();
	for_each_online_cpu(cpu) {
		struct x60pf_call c = { .fid = X60PF_FID_SET, .arg = on ? 1 : 0 };

		if (only_cpu >= 0 && cpu != only_cpu)
			continue;
		smp_call_function_single(cpu, x60pf_do, &c, 1);
		if (c.err) {
			pr_err("x60pf: cpu%d SBI hata %ld\n", cpu, c.err);
			ret = -EIO;
		}
	}
	cpus_read_unlock();
	return ret;
}

static int x60pf_show(struct seq_file *m, void *v)
{
	int cpu;

	cpus_read_lock();
	for_each_online_cpu(cpu) {
		struct x60pf_call c = { .fid = X60PF_FID_GET };

		smp_call_function_single(cpu, x60pf_do, &c, 1);
		if (c.err)
			seq_printf(m, "cpu%d hata %ld\n", cpu, c.err);
		else
			seq_printf(m, "cpu%d msetup=0x%lx prefetch=%s\n", cpu, c.val,
				   (c.val & MSETUP_PFE) ? "ACIK" : "KAPALI");
	}
	cpus_read_unlock();
	return 0;
}

static int x60pf_open(struct inode *inode, struct file *file)
{
	return single_open(file, x60pf_show, NULL);
}

static ssize_t x60pf_write(struct file *f, const char __user *ubuf,
			   size_t len, loff_t *off)
{
	char buf[32];
	int on, cpu = -1, n, ret;

	if (len == 0 || len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = 0;
	n = sscanf(buf, "%d %d", &on, &cpu);
	if (n < 1)
		return -EINVAL;
	ret = x60pf_set_all(on, n == 2 ? cpu : -1);
	return ret ? ret : len;
}

static const struct proc_ops x60pf_ops = {
	.proc_open	= x60pf_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
	.proc_write	= x60pf_write,
};

static int __init x60pf_init(void)
{
	long vendor = sbi_get_mvendorid();

	x60pf_eid = X60PF_EXT_BASE + ((unsigned long)vendor & 0xffffffUL);
	if (sbi_probe_extension(x60pf_eid) <= 0) {
		pr_err("x60pf: OpenSBI'de 0x%lx uzantisi yok (mvendorid 0x%lx). "
		       "Yamali OpenSBI yuklu mu?\n", x60pf_eid, vendor);
		return -ENODEV;
	}
	x60pf_entry = proc_create("x60_pf", 0644, NULL, &x60pf_ops);
	if (!x60pf_entry)
		return -ENOMEM;
	pr_info("x60pf: hazir, EID 0x%lx, /proc/x60_pf\n", x60pf_eid);
	return 0;
}

static void __exit x60pf_exit(void)
{
	proc_remove(x60pf_entry);
	x60pf_set_all(1, -1);	/* kartı başkalarına prefetcher açık bırak */
	pr_info("x60pf: kaldirildi, prefetcher tum CPU'larda acildi\n");
}

module_init(x60pf_init);
module_exit(x60pf_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("SpacemiT X60 data prefetcher toggle via vendor SBI extension");
