import os                  # чтение переменных окружения
import json                # сериализация голоса в JSON
import pika                # клиент RabbitMQ
import redis               # клиент Redis
from flask import Flask, request, jsonify  # веб-фреймворк

# Создаём Flask-приложение
app = Flask(__name__)

# Конфигурация из переменных окружения
# Второй аргумент get() — значение по умолчанию
RABBITMQ_URL = os.environ.get("RABBITMQ_URL", "amqp://guest:guest@rabbitmq:5672/")
REDIS_HOST = os.environ.get("REDIS_HOST", "redis")
QUEUE_NAME = os.environ.get("QUEUE_NAME", "votes")

# Клиент Redis. Создаётся один раз на процесс.
# decode_responses=True — возвращать строки
r = redis.Redis(host=REDIS_HOST, port=6379, decode_responses=True)


def get_channel():
    """Открыть соединение с RabbitMQ и вернуть (connection, channel)."""
    params = pika.URLParameters(RABBITMQ_URL)   # разобрать URL в параметры
    connection = pika.BlockingConnection(params) # синхронное соединение
    channel = connection.channel()               # логическая сессия внутри соединения
    # Объявить очередь durable=True: переживёт перезапуск брокера.
    channel.queue_declare(queue=QUEUE_NAME, durable=True)
    return connection, channel


# Обработчик HTTP-запроса
@app.route("/vote/", methods=["POST"])
def vote():
    # Достаём голос
    data = request.form.get("vote") or (request.json or {}).get("vote")
    if not data:
        # Голос не передан — ошибка клиента, код 400.
        return jsonify({"error": "no vote provided"}), 400

    try:
        connection, channel = get_channel()

        # Публикация сообщения в очередь votes.
        channel.basic_publish(
            exchange="",                  # сообщение идёт в очередь по routing_key
            routing_key=QUEUE_NAME,       # имя очереди
            body=json.dumps({"vote": data}),  # тело сообщения 
            # delivery_mode=2 — persistent: сообщение сохранится на диске и переживёт перезапуск.
            properties=pika.BasicProperties(delivery_mode=2),
        )
        connection.close()                # закрыть соединение, чтобы не копить их
    except Exception as e:
        # Ошибка сервера, код 500.
        return jsonify({"error": str(e)}), 500

    # 202 Accepted: голос принят в обработку, но ещё не посчитан.
    return jsonify({"status": "accepted", "vote": data}), 202


# Обработчик HTTP-запроса 
@app.route("/stats/", methods=["GET"])
def stats():
    # Прочитать всю хэш-таблицу stats из Redis
    raw = r.hgetall("stats")
    # Redis хранит значения строками — преобразуем в int.
    stats = {k: int(v) for k, v in raw.items()}
    return jsonify(stats)


# health: если web отвечает — он жив.
@app.route("/health", methods=["GET"])
def health():
    return jsonify({"status": "ok"})


# Запуск Flask-сервера
if __name__ == "__main__":
    # host="0.0.0.0" — слушать на всех интерфейсах
    app.run(host="0.0.0.0", port=8080)
