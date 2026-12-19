#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/version.h>

#define DEVICE_NAME       "myzero"
#define DEVICE_SIZE_BYTES (1024 * 1024)

static struct gendisk       *myzero_disk;
static struct request_queue *myzero_queue;
static struct blk_mq_tag_set myzero_tag_set;

static blk_status_t myzero_queue_rq(struct blk_mq_hw_ctx *hctx,
                                    const struct blk_mq_queue_data *bd)
{
    struct request *req = bd->rq;
    struct bio_vec bvec;
    struct req_iterator iter;

    blk_mq_start_request(req);

    if (req_op(req) == REQ_OP_READ) {
        rq_for_each_segment(bvec, req, iter) {
            char *buf = page_address(bvec.bv_page) + bvec.bv_offset;
            memset(buf, 0, bvec.bv_len);
        }
        blk_mq_end_request(req, BLK_STS_OK);
    } else if (req_op(req) == REQ_OP_WRITE) {
        blk_mq_end_request(req, BLK_STS_OK);
    } else {
        blk_mq_end_request(req, BLK_STS_IOERR);
    }

    return BLK_STS_OK;
}

static const struct blk_mq_ops myzero_mq_ops = {
    .queue_rq = myzero_queue_rq,
};

static const struct block_device_operations myzero_fops = {
    .owner = THIS_MODULE,
};

static int __init myzero_init(void)
{
    int ret;

    myzero_tag_set.ops = &myzero_mq_ops;
    myzero_tag_set.nr_hw_queues = 1;
    myzero_tag_set.queue_depth  = 128;
    myzero_tag_set.numa_node    = NUMA_NO_NODE;
    myzero_tag_set.cmd_size     = 0;

    ret = blk_mq_alloc_tag_set(&myzero_tag_set);
    if (ret) {
        pr_err("myzero: failed to allocate tag set\n");
        return ret;
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 9, 0)
    {
        struct queue_limits lim = {
            .logical_block_size  = SECTOR_SIZE,
            .physical_block_size = SECTOR_SIZE,
            .max_hw_sectors      = 128,
            .max_segments        = 128,
        };
        myzero_disk = blk_mq_alloc_disk(&myzero_tag_set, &lim, NULL);
    }
#else
    myzero_disk = blk_mq_alloc_disk(&myzero_tag_set, NULL);
#endif

    if (IS_ERR(myzero_disk)) {
        ret = PTR_ERR(myzero_disk);
        pr_err("myzero: failed to allocate disk\n");
        myzero_disk = NULL;
        blk_mq_free_tag_set(&myzero_tag_set);
        return ret;
    }

    myzero_queue = myzero_disk->queue;

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 9, 0)
    blk_queue_logical_block_size(myzero_queue, SECTOR_SIZE);
    blk_queue_physical_block_size(myzero_queue, SECTOR_SIZE);
    blk_queue_max_hw_sectors(myzero_queue, 128);
    blk_queue_max_segments(myzero_queue, 128);
#endif

    myzero_disk->major        = 0;
    myzero_disk->first_minor  = 0;
    myzero_disk->fops         = &myzero_fops;
    myzero_disk->private_data = NULL;
    strscpy(myzero_disk->disk_name, DEVICE_NAME, DISK_NAME_LEN);
    set_capacity(myzero_disk, DEVICE_SIZE_BYTES / SECTOR_SIZE);

    ret = add_disk(myzero_disk);
    if (ret) {
        pr_err("myzero: failed to add disk\n");
        put_disk(myzero_disk);
        myzero_disk = NULL;
        blk_mq_free_tag_set(&myzero_tag_set);
        return ret;
    }

    pr_info("myzero: device registered\n");
    return 0;
}

static void __exit myzero_exit(void)
{
    if (!myzero_disk) {
        pr_info("myzero: nothing to unload\n");
        return;
    }

    del_gendisk(myzero_disk);
    put_disk(myzero_disk);
    myzero_disk = NULL;
    blk_mq_free_tag_set(&myzero_tag_set);
    pr_info("myzero: module unloaded\n");
}

module_init(myzero_init);
module_exit(myzero_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Student");
MODULE_DESCRIPTION("Block device that returns zeros on read");
