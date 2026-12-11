import os 
import json 
import time 
import signal 
import sys 
import pika 

RABBITMQ_URL = os.environ.get( 
    "RABBITMQ_URL",
    "amqp://guest:guest@rabbitmq:5672/"
)
QUEUE_NAME = os.environ.get(                # очередь с голосами
    "QUEUE_NAME",
    "votes"
)
RESULT_QUEUE_NAME = os.environ.get(         # очередь с результатами
    "RESULT_QUEUE_NAME",
    "results"
)

connection = None 
channel = None


def handle_sigterm(signum, frame):          # вызывается при SIGTERM
    print("[worker] SIGTERM received, stopping...", flush=True) 
    try:
        if channel is not None:             # если канал открыт
            channel.stop_consuming()        # перестать брать новые сообщения
    except Exception:
        pass 
    try:
        if connection is not None:          # если соединение открыто
            connection.close()              # закрыть
    except Exception:
        pass
    sys.exit(0)                             # выйти с кодом 0


def process_vote(vote):                     # обработка одного голоса
    time.sleep(0.5) 
    print(f"[worker] processed vote: {vote}", flush=True)


def main(): 
    global connection, channel 

    params = pika.URLParameters(RABBITMQ_URL) 
    connection = pika.BlockingConnection(params) 
    channel = connection.channel() 

    channel.queue_declare(                             # объявить очередь голосов
        queue=QUEUE_NAME,
        durable=True 
    )
    channel.queue_declare(                             # объявить очередь результатов
        queue=RESULT_QUEUE_NAME,
        durable=True
    )
    channel.basic_qos(prefetch_count=1)                # брать по одному сообщению

    def callback(ch, method, properties, body):        # на каждое сообщение из "votes"
        try:
            payload = json.loads(body) 
            process_vote(payload["vote"])              # обработать голос

            ch.basic_publish(                          # положить результат
                exchange="", 
                routing_key=RESULT_QUEUE_NAME,         # в очередь "results"
                body=json.dumps({"vote": payload["vote"]}), 
                properties=pika.BasicProperties(
                    delivery_mode=2 
                ),
            )
            ch.basic_ack(delivery_tag=method.delivery_tag)  # подтвердить исходное сообщение
        except Exception as e:
            print(f"[worker] error: {e}", flush=True)
            ch.basic_nack(                             # отклонить сообщение
                delivery_tag=method.delivery_tag,
                requeue=True                           # вернуть в очередь
            )

    signal.signal(signal.SIGTERM, handle_sigterm)      # обработчик SIGTERM

    channel.basic_consume(                             # подписаться на очередь "votes"
        queue=QUEUE_NAME,
        on_message_callback=callback
    )
    print("[worker] waiting for messages", flush=True)
    channel.start_consuming() 


if __name__ == "__main__":  
    main() 
