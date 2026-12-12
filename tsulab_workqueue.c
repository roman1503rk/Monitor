#include <linux/module.h> 
#include <linux/kernel.h> 
#include <linux/init.h>
#include <linux/workqueue.h>  
#include <linux/slab.h> 
#include <linux/random.h>  
#include <linux/delay.h>  
#include <linux/mutex.h> 
#include <linux/list.h> 

/* Параметры очереди и работ */
#define LAB_QUEUE_NAME   "tsulab_queue" 
#define LAB_MAX_ACTIVE   2               // сколько работ выполняется одновременно
#define LAB_DEFAULT_JOBS 4               // сколько работ ставим при загрузке
#define LAB_MAX_STAGES   5               // максимум этапов в одной работе
#define LAB_STAGE_MS     1000            // длительность этапа

struct lab_work {
    struct work_struct work;
    struct list_head   node; 
    unsigned int id; 
    unsigned int stages;
    unsigned int completed;
    bool         cancelled;
};

static struct workqueue_struct *lab_queue;   // собственная очередь работ
static LIST_HEAD(lab_works);                 // список всех живых работ
static DEFINE_MUTEX(lab_lock); 
static atomic_t lab_next_id = ATOMIC_INIT(0);// счётчик для выдачи id
static unsigned int lab_total_created;       // сколько работ создано
static unsigned int lab_total_finished;      // сколько завершено
static unsigned int lab_total_cancelled;     // сколько отменено

static void lab_work_handler(struct work_struct *work)
{
    // Получаем указатель на нашу структуру
    struct lab_work *item = container_of(work, struct lab_work, work);
    unsigned int stage;
    bool cancelled = false;

    pr_info("tsulab: work %u started (%u stages)\n",
            item->id, item->stages);
    // Последовательно выполняем этапы
    for (stage = 0; stage < item->stages; ++stage) {
        // Проверяем флаг отмены
        mutex_lock(&lab_lock);
        cancelled = item->cancelled;
        mutex_unlock(&lab_lock);
        if (cancelled)
            break;
        // Лог: id работы, номер этапа, всего этапов
        pr_info("tsulab: work %u: stage %u/%u\n",
                item->id, stage + 1, item->stages);

        msleep(LAB_STAGE_MS);
        // Отмечаем выполненный этап под замком
        mutex_lock(&lab_lock);
        item->completed = stage + 1;
        mutex_unlock(&lab_lock);
    }

    // Фиксируем результат: завершено или отменено
    mutex_lock(&lab_lock);
    if (item->cancelled || cancelled) {
        lab_total_cancelled++;

        pr_info("tsulab: work %u cancelled after %u/%u stages\n",
                item->id, item->completed, item->stages);
    } else {
        lab_total_finished++;
        pr_info("tsulab: work %u finished (%u/%u stages)\n",
                item->id, item->completed, item->stages);
    }
    list_del(&item->node); // Убираем из глобального списка
    mutex_unlock(&lab_lock);

    kfree(item); // освобождаем память: работа больше не в очереди
}

// Создать работу и поставить её в очередь
static int lab_enqueue_work(unsigned int stages)
{
    struct lab_work *item;
    bool queued;

    // Ограничиваем число этапов
    if (stages == 0)
        stages = 1;
    if (stages > LAB_MAX_STAGES)
        stages = LAB_MAX_STAGES;

    // Выделяем память под работу
    item = kzalloc(sizeof(*item), GFP_KERNEL);
    if (!item)
        return -ENOMEM;

    // Заполняем поля
    item->id        = atomic_inc_return(&lab_next_id) - 1;
    item->stages    = stages;
    item->completed = 0;
    item->cancelled = false;
    INIT_WORK(&item->work, lab_work_handler);  // связываем work с обработчиком
    INIT_LIST_HEAD(&item->node);

    // Добавляем в глобальный список под замком
    mutex_lock(&lab_lock);
    list_add_tail(&item->node, &lab_works);
    lab_total_created++;
    mutex_unlock(&lab_lock);

    // Ставим в очередь. false — работа уже в очереди/выполняется
    queued = queue_work(lab_queue, &item->work);
    if (!queued) {
        mutex_lock(&lab_lock);
        list_del(&item->node);
        lab_total_created--;
        mutex_unlock(&lab_lock);
        kfree(item);
        return -EAGAIN;
    }

    pr_info("tsulab: work %u queued (%u stages)\n", item->id, item->stages);
    return 0;
}

// Инициализация модуля: создаём очередь и ставим несколько работ.
static int __init tsulab_init(void)
{
    int i;

    pr_info("tsulab: loading module\n");

    // Собственная очередь: имя, флаги, максимум одновременных работ
    lab_queue = alloc_workqueue(LAB_QUEUE_NAME, WQ_UNBOUND, LAB_MAX_ACTIVE);
    if (!lab_queue) {
        pr_err("tsulab: alloc_workqueue failed\n");
        return -ENOMEM;
    }

    // Ставим несколько работ
    for (i = 0; i < LAB_DEFAULT_JOBS; i++) {
        unsigned int stages = 1 + get_random_u32_below(LAB_MAX_STAGES);
        int ret = lab_enqueue_work(stages);
        if (ret)
            pr_warn("tsulab: failed to enqueue job %d: %d\n", i, ret);
    }

    pr_info("tsulab: module loaded, queue created, %d jobs queued\n",
            LAB_DEFAULT_JOBS);
    return 0;   // загрузка завершается
}

// Выгрузка модуля: отменяем работы, дожидаемся, освобождаем ресурсы.
static void __exit tsulab_exit(void)
{
    struct lab_work *item, *tmp;

    pr_info("tsulab: unloading module\n");

    // Помечаем все работы как отменённые
    mutex_lock(&lab_lock);
    list_for_each_entry(item, &lab_works, node)
        item->cancelled = true;
    mutex_unlock(&lab_lock);

    // Ждём завершения всех работ, стоящих в очереди до этого момента
    flush_workqueue(lab_queue);

    // Если что-то осталось в списке — освобождаем
    mutex_lock(&lab_lock);
    list_for_each_entry_safe(item, tmp, &lab_works, node) {
        lab_total_cancelled++;
        pr_info("tsulab: work %u cancelled (%u/%u stages)\n",
                item->id, item->completed, item->stages);
        list_del(&item->node);
        kfree(item);
    }
    mutex_unlock(&lab_lock);

    // Уничтожаем очередь
    destroy_workqueue(lab_queue);

    // Итоговый лог
    pr_info("tsulab: module unloaded. created=%u finished=%u cancelled=%u\n",
            lab_total_created, lab_total_finished, lab_total_cancelled);
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("TSU Lab");
MODULE_DESCRIPTION("Long-running works via workqueue for OS lab 04");