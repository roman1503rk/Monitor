import os                  # чтение переменных окружения
import json
import time                # sleep для имитации длительной обработки
import pika                # клиент RabbitMQ
import redis               # клиент Redis

# Конфигурация из переменных окружения
RABBITMQ_URL = os.environ.get("RABBITMQ_URL", "amqp://guest:guest@rabbitmq:5672/")
REDIS_HOST = os.environ.get("REDIS_HOST", "redis")
QUEUE_NAME = os.environ.get("QUEUE_NAME", "votes")

# Клиент Redis, один на процесс
r = redis.Redis(host=REDIS_HOST, port=6379, decode_responses=True)


def process_vote(vote):
    # Имитация длительной обработки
    time.sleep(0.5)
    # hincrby атомарен, поэтому несколько воркеров могут писать без гонок.
    r.hincrby("stats", vote, 1)

    # показывать строку немедленно, а не по накоплению.
    print(f"[worker] processed vote: {vote}", flush=True)


def main():
    params = pika.URLParameters(RABBITMQ_URL)
    connection = pika.BlockingConnection(params)   # синхронное соединение
    channel = connection.channel()
    # Если параметры не совпадут — RabbitMQ вернёт ошибку.
    channel.queue_declare(queue=QUEUE_NAME, durable=True)

    # воркер берёт не больше одного неподтверждённого сообщения за раз.
    # Пока не подтвердил текущее — следующее не получит.
    # Благодаря этому сообщения распределяются между воркерами.
    channel.basic_qos(prefetch_count=1)

    def callback(ch, method, properties, body):
        try:
            payload = json.loads(body)
            process_vote(payload["vote"])       # обработать голос
            # RabbitMQ удалит сообщение из очереди.
            ch.basic_ack(delivery_tag=method.delivery_tag)
        except Exception as e:
            print(f"[worker] error: {e}", flush=True)
            # Отклонить сообщение и вернуть в очередь — другой воркер попробует снова.
            ch.basic_nack(delivery_tag=method.delivery_tag, requeue=True)

    # На каждое сообщение вызывать callback.
    channel.basic_consume(queue=QUEUE_NAME, on_message_callback=callback)

    print("[worker] waiting for messages", flush=True)
    # Блокирующий цикл потребления: работает, пока не прервут
    channel.start_consuming()


if __name__ == "__main__":
    main()
