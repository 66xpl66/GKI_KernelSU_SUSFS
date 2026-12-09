// SPDX-License-Identifier: GPL-2.0
/*
 * mdshim - 为 Fuutao 内核重新导出被 CONFIG_TRIM_UNUSED_KSYMS 裁掉的 block 层符号
 *
 * 背景：
 *   Fuutao 内核开了 TRIM_UNUSED_KSYMS，厂商模块用不到的导出符号被从 __ksymtab 移除，
 *   但函数本体仍在 vmlinux 里（/proc/kallsyms 有 text 地址）。
 *   md 的 raid1/raid10/raid456 模块依赖 bio_trim / bio_copy_data / bio_clone_fast /
 *   bio_devname / bio_free_pages / badblocks_check，加载时报 Unknown symbol。
 *
 * 做法：
 *   用 register_kprobe()（该符号仍导出）按名字取到真实函数地址，
 *   再以完全相同的原型定义同名包装函数并 EXPORT_SYMBOL，
 *   使 genksyms 计算出的 CRC 与被依赖方一致，从而通过 MODVERSIONS 校验。
 *
 * 注意：包装函数保持与内核原型逐字一致，否则 CRC 不匹配，模块加载会报
 *       "disagrees about version of symbol"。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/bio.h>
#include <linux/badblocks.h>

static unsigned long lookup_addr(const char *name)
{
	struct kprobe kp;
	unsigned long addr = 0;

	memset(&kp, 0, sizeof(kp));
	kp.symbol_name = name;

	if (register_kprobe(&kp) == 0) {
		addr = (unsigned long)kp.addr;
		unregister_kprobe(&kp);
	}
	return addr;
}

static unsigned long addr_bio_clone_fast;
static unsigned long addr_bio_devname;
static unsigned long addr_bio_copy_data;
static unsigned long addr_bio_free_pages;
static unsigned long addr_bio_trim;
static unsigned long addr_badblocks_check;

struct bio *bio_clone_fast(struct bio *bio, gfp_t gfp_mask, struct bio_set *bs)
{
	return ((struct bio *(*)(struct bio *, gfp_t, struct bio_set *))
		addr_bio_clone_fast)(bio, gfp_mask, bs);
}
EXPORT_SYMBOL(bio_clone_fast);

const char *bio_devname(struct bio *bio, char *buf)
{
	return ((const char *(*)(struct bio *, char *))addr_bio_devname)(bio, buf);
}
EXPORT_SYMBOL(bio_devname);

void bio_copy_data(struct bio *dst, struct bio *src)
{
	((void (*)(struct bio *, struct bio *))addr_bio_copy_data)(dst, src);
}
EXPORT_SYMBOL(bio_copy_data);

void bio_free_pages(struct bio *bio)
{
	((void (*)(struct bio *))addr_bio_free_pages)(bio);
}
EXPORT_SYMBOL(bio_free_pages);

void bio_trim(struct bio *bio, int offset, int size)
{
	((void (*)(struct bio *, int, int))addr_bio_trim)(bio, offset, size);
}
EXPORT_SYMBOL(bio_trim);

int badblocks_check(struct badblocks *bb, sector_t s, int sectors,
		    sector_t *first_bad, int *bad_sectors)
{
	return ((int (*)(struct badblocks *, sector_t, int, sector_t *, int *))
		addr_badblocks_check)(bb, s, sectors, first_bad, bad_sectors);
}
EXPORT_SYMBOL(badblocks_check);

static int __init mdshim_init(void)
{
	struct {
		const char *name;
		unsigned long *slot;
	} tab[] = {
		{ "bio_clone_fast",  &addr_bio_clone_fast  },
		{ "bio_devname",     &addr_bio_devname     },
		{ "bio_copy_data",   &addr_bio_copy_data   },
		{ "bio_free_pages",  &addr_bio_free_pages  },
		{ "bio_trim",        &addr_bio_trim        },
		{ "badblocks_check", &addr_badblocks_check },
	};
	int i, missing = 0;

	for (i = 0; i < ARRAY_SIZE(tab); i++) {
		*tab[i].slot = lookup_addr(tab[i].name);
		if (!*tab[i].slot) {
			pr_err("mdshim: 无法定位 %s\n", tab[i].name);
			missing++;
		} else {
			pr_info("mdshim: %s @ 0x%lx\n", tab[i].name, *tab[i].slot);
		}
	}

	if (missing) {
		pr_err("mdshim: %d 个符号缺失，放弃加载\n", missing);
		return -ENOENT;
	}

	pr_info("mdshim: 6 个 block 层符号已重新导出\n");
	return 0;
}

static void __exit mdshim_exit(void)
{
	pr_info("mdshim: unloaded\n");
}

module_init(mdshim_init);
module_exit(mdshim_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Re-export trimmed block symbols for md raid modules");
