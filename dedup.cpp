#include <openssl/sha.h>
#include <filesystem>
#include <iostream>
#include <unordered_map>
#include <vector>
#include <string>
#include <fstream>

using namespace std;
namespace fs = filesystem;

string sha(const fs::path &fpath) // Принимает путь к файлу, возвращает SHA-1 из 20 байт
{
    ifstream file(fpath, ios::binary); // Открываем файл в бинарном режиме
    if (!file)
    {
        return ""; // Если файл не открылся — возвращаем пустую строку
    }

    // Создаём контекст хэширования и инициализируем его алгоритмом SHA-1
    SHA_CTX ctx;
    SHA1_Init(&ctx);

    char buffer[8192]; // Буфер для чтения файла кусками по 8 КБ
    while (file) 
    {
        file.read(buffer, sizeof(buffer)); // Читаем до 8192 байт
        if (file.gcount() > 0) // Сколько байт прочитано в последнем вызове
        {
            SHA1_Update(&ctx, buffer, file.gcount()); // Подмешивает прочитанные байты в контекст
        }
    }

    unsigned char hash[SHA_DIGEST_LENGTH]; // SHA_DIGEST_LENGTH = 20
    SHA1_Final(hash, &ctx); // Завершает хэширование
    return string(reinterpret_cast<const char *>(hash), SHA_DIGEST_LENGTH);
}

int main(int argc, char **argv) 
{
    // Проверяем, что передан аргумент — путь к каталогу
    if (argc < 2) 
    {
        cerr << "Usage: " << argv[0] << " <dir>\n";
        return 1;
    }

    // Проверяем, что это действительно каталог
    fs::path root(argv[1]);
    if (!fs::is_directory(root)) 
    {
        cerr << "Not a directory: " << root << "\n";
        return 1;
    }

    unordered_map<string, vector<fs::path>> groups; // Главная структура данных: хэш - список путей с этим хэшем

    for (const auto &entry : fs::recursive_directory_iterator(root)) // Рекурсивный обход: заходит в подкаталоги, возвращает directory_entry для каждого элемента
    {
        if (!entry.is_regular_file()) // работаем только с обычными файлами
        {
            continue;
        }

        // Считаем хэш. Если файл не открылся — пропускаем
        string h = sha(entry.path());
        if (h.empty())
        {
            continue;
        }
        // Добавляем путь в группу с этим хэшем
        groups[h].push_back(entry.path());
    }

    // Идём по всем группам. Если в группе один файл — уникальный, трогать не надо
    for (auto &g : groups) 
    {
        auto &files = g.second;
        if (files.size() < 2)
        {
            continue;
        }
        const fs::path &keeper = files[0]; // Первый файл в группе — оставляемый. Остальные ссылки

        // Идём по остальным файлам группы. victim — тот, который заменим ссылкой
        for (size_t i = 1; i < files.size(); ++i) 
        {
            const fs::path &victim = files[i];

            // Строим временное имя
            fs::path tmp = victim;
            tmp += ".tmp";

            error_code ec; // способ получить ошибку без исключений

            // Переименовываем
            fs::rename(victim, tmp, ec);
            if (ec) 
            {
                cerr << "rename " << victim << ": " << ec.message() << "\n";
                continue;
            }

            // Создаём жёсткую ссылку
            fs::create_hard_link(keeper, victim, ec);
            if (ec) 
            {
                cerr << "link " << victim << " -> " << keeper
                     << ": " << ec.message() << "\n";
                fs::rename(tmp, victim);
                continue;
            }

            // Удаляем tmp
            fs::remove(tmp, ec);
            if (ec)
            {
                cerr << "remove " << tmp << ": " << ec.message() << "\n";
            }
        }
    }

    return 0;
}
