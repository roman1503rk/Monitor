import os
import json
import threading
import pika
from flask import Flask, request, jsonify

app = Flask(__name__)

RABBITMQ_URL = os.environ.get(              # читаем адрес брокера из окружения
    "RABBITMQ_URL",
    "amqp://guest:guest@rabbitmq:5672/"
)
QUEUE_NAME = os.environ.get(                # имя очереди с голосами
    "QUEUE_NAME",
    "votes"
)
RESULT_QUEUE_NAME = os.environ.get(         # имя очереди с результатами
    "RESULT_QUEUE_NAME",
    "results" 
)

stats = {} 
stats_lock = threading.Lock()               # замок, чтобы потоки не писали одновременно


def start_result_consumer():                # читает результаты из RabbitMQ
    params = pika.URLParameters(RABBITMQ_URL) 
    connection = pika.BlockingConnection(params) 
    channel = connection.channel()
    channel.queue_declare( 
        queue=RESULT_QUEUE_NAME,
        durable=True
    )

    def callback(ch, method, properties, body): # вызывается на каждое сообщение
        try:
            payload = json.loads(body)
            vote = payload["vote"] # достаём вариант голоса
            with stats_lock:  # под замком, чтобы не было гонок
                stats[vote] = stats.get(vote, 0) + 1   
            ch.basic_ack(delivery_tag=method.delivery_tag)  #удалить из очереди
        except Exception as e:                         # если что-то пошло не так
            print(f"[web] result error: {e}", flush=True) 
            ch.basic_nack(  
                delivery_tag=method.delivery_tag,
                requeue=True                           # вернуть в очередь
            )

    channel.basic_qos(prefetch_count=1)                # брать не больше одного сообщения за раз
    channel.basic_consume(                             # подписаться на очередь
        queue=RESULT_QUEUE_NAME,
        on_message_callback=callback
    )
    print("[web] result consumer started", flush=True) 
    channel.start_consuming()  


def get_channel():
    params = pika.URLParameters(RABBITMQ_URL)
    connection = pika.BlockingConnection(params) 
    channel = connection.channel()
    channel.queue_declare(  
        queue=QUEUE_NAME,
        durable=True
    )
    return connection, channel 


@app.route("/vote/", methods=["POST"]) 
def vote():                                 # функция-обработчик
    data = request.form.get("vote") or (request.json or {}).get("vote") 
    if not data:                            # если голос не передан
        return jsonify({"error": "no vote provided"}), 400  

    try: 
        connection, channel = get_channel()
        channel.basic_publish( 
            exchange="", 
            routing_key=QUEUE_NAME, 
            body=json.dumps({"vote": data}),
            properties=pika.BasicProperties(
                delivery_mode=2 
            ),
        )
        connection.close() 
    except Exception as e: 
        return jsonify({"error": str(e)}), 500 

    return jsonify({"status": "accepted", "vote": data}), 202 


@app.route("/stats/", methods=["GET"]) 
def get_stats(): 
    with stats_lock: 
        return jsonify(dict(stats))


@app.route("/health", methods=["GET"])
def health(): 
    return jsonify({"status": "ok"}) 


if __name__ == "__main__": 
    t = threading.Thread(
        target=start_result_consumer,  
        daemon=True 
    )
    t.start() 
    app.run(host="0.0.0.0", port=8080) 
