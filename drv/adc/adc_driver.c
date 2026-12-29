/* FS6818 ADC。ioctl 选择通道，read 触发一次转换并返回 12 位原始值。 */
#include <linux/clk.h>
#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <mach/platform.h>
#include <mach/devices.h>
#include <mach/soc.h>

#include "adc_regs.h"
#include <uapi/adc_ioctl.h>

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Driver for S5P6818's adc");
MODULE_AUTHOR("Farsight yanfa <support@farsight.com.cn>");
MODULE_VERSION("V1.0");

#define DEVICE_NAME "adc"
#define ADC_TIMEOUT_MS 100

struct adc_dev {
	atomic_t opened;
	struct resource *mem_res;
	struct resource *irq_res;
	void __iomem *base_addr;
	wait_queue_head_t waitq;
	int flag_irq;
	struct clk *clk;
};

static struct adc_dev *adc_dev;

/* dev_init：配置 ADC 分频、采样时序和转换完成中断。 */
static void dev_init(struct adc_dev *dev)
{
	/* 初始化分频与采样时序，清除旧中断后再允许转换完成中断。 */
#ifdef S5P4418_ADC
	writel(readl(dev->base_addr + CON) | (0xff << APSV_BITP) | BIT(APEN_BITP),
	       dev->base_addr + CON);
#else
	unsigned int prescaler = readl(dev->base_addr + PRESCALERCON);

	writel((DATA_SEL_VAL << DATA_SEL_BITP) | (CLK_CNT_VAL << CLK_CNT_BITP),
	       dev->base_addr + CON);
	prescaler = (prescaler & ~(0x3ff << PRES_BITP)) | (0xff << PRES_BITP);
	writel(prescaler, dev->base_addr + PRESCALERCON);
	writel(prescaler | BIT(APEN_BITP), dev->base_addr + PRESCALERCON);
#endif
	writel(BIT(AICL_BITP), dev->base_addr + CLRINT);
	writel(BIT(AIEN_BITP), dev->base_addr + INTENB);
}

/* adc_irq_handler：清除转换中断并唤醒等待采样的进程。 */
static irqreturn_t adc_irq_handler(int irqno, void *devid)
{
	struct adc_dev *dev = devid;

	writel(BIT(AICL_BITP), dev->base_addr + CLRINT);
	dev->flag_irq = 1;
	wake_up_interruptible(&dev->waitq);
	return IRQ_HANDLED;
}

/* dev_read：启动一次 ADC 转换并把 12 位结果复制到用户空间。 */
static ssize_t dev_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
	struct adc_dev *dev = file->private_data;
	long ready;
	int data;

	if (count != sizeof(data))
		return -EINVAL;

	/* 先清标志再启动，避免丢失先于 wait 到达的中断。超时交给采样线程处理。 */
	dev->flag_irq = 0;
	writel(readl(dev->base_addr + CON) | BIT(ADEN_BITP), dev->base_addr + CON);
	ready = wait_event_interruptible_timeout(dev->waitq, dev->flag_irq,
						msecs_to_jiffies(ADC_TIMEOUT_MS));
	if (ready <= 0)
		return ready ? ready : -ETIMEDOUT;

	data = readl(dev->base_addr + DAT) & 0xfff;
	if (copy_to_user(buf, &data, sizeof(data)))
		return -EFAULT;
	return sizeof(data);
}

/* dev_ioctl：切换 ADC 当前采样通道。 */
static long dev_ioctl(struct file *file, unsigned int cmd, unsigned long channel)
{
	struct adc_dev *dev = file->private_data;
	unsigned int control;

	/* 随板 ADC 接口直接传通道号，和 LED 的指针参数不同。 */
	if (cmd != ADC_SET_CHANNEL || channel > 7)
		return -EINVAL;
	control = readl(dev->base_addr + CON) & ~(7 << ASEL_BITP);
	writel(control | (channel << ASEL_BITP), dev->base_addr + CON);
	return 0;
}

/* dev_open：独占打开 ADC 并映射板载寄存器资源。 */
static int dev_open(struct inode *inode, struct file *filp)
{
	struct adc_dev *dev = adc_dev;
	int err;

	/* 选择器与转换中断由所有通道共享，同一时刻只允许打开一次。 */
	if (atomic_cmpxchg(&dev->opened, 0, 1))
		return -EBUSY;
	init_waitqueue_head(&dev->waitq);
	dev->base_addr = ioremap(dev->mem_res->start, resource_size(dev->mem_res));
	if (!dev->base_addr) {
		err = -ENOMEM;
		goto unlock;
	}
	dev->clk = clk_get(NULL, "adc");
	if (IS_ERR(dev->clk)) {
		err = PTR_ERR(dev->clk);
		goto unmap;
	}
	err = clk_enable(dev->clk);
	if (err)
		goto put_clk;
	err = request_irq(dev->irq_res->start, adc_irq_handler,
			  IRQF_DISABLED, DEVICE_NAME, dev);
	if (err)
		goto disable_clk;
	dev_init(dev);
	filp->private_data = dev;
	return 0;

disable_clk:
	clk_disable(dev->clk);
put_clk:
	clk_put(dev->clk);
unmap:
	iounmap(dev->base_addr);
unlock:
	atomic_set(&dev->opened, 0);
	return err;
}

static int dev_release(struct inode *inode, struct file *filp)
{
	struct adc_dev *dev = filp->private_data;
	free_irq(dev->irq_res->start, dev);
	clk_disable(dev->clk);
	clk_put(dev->clk);
	iounmap(dev->base_addr);
	atomic_set(&dev->opened, 0);
	return 0;
}

static const struct file_operations adc_ops = {
	.owner = THIS_MODULE,
	.open = dev_open,
	.release = dev_release,
	.read = dev_read,
	.unlocked_ioctl = dev_ioctl,
};

static struct miscdevice adc_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = DEVICE_NAME,
	.fops = &adc_ops,
};

/* 板级平台设备提供寄存器和中断号，打开 /dev/adc 时再申请时钟和 IRQ。 */
static int adc_probe(struct platform_device *pdev)
{
	int err;

	adc_dev = kzalloc(sizeof(*adc_dev), GFP_KERNEL);
	if (!adc_dev)
		return -ENOMEM;

	adc_dev->mem_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	adc_dev->irq_res = platform_get_resource(pdev, IORESOURCE_IRQ, 0);
	if (!adc_dev->mem_res || !adc_dev->irq_res) {
		err = -ENODEV;
		goto fail;
	}
	err = misc_register(&adc_misc);
	if (!err)
		return 0;
fail:
	kfree(adc_dev);
	return err;
}

static int adc_remove(struct platform_device *pdev)
{
	misc_deregister(&adc_misc);
	kfree(adc_dev);
	return 0;
}

static struct platform_driver adc_driver = {
	.driver = {
		.name = "fs6818-adc",
		.owner = THIS_MODULE,
	},
	.probe = adc_probe,
	.remove = adc_remove,
};

module_platform_driver(adc_driver);
