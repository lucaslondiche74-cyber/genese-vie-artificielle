#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace gen {

// Pool de threads persistant pour des boucles parallèles courtes et fréquentes.
// Les threads restent en vie entre deux ticks : on évite le coût de création.
// Le thread appelant participe au travail.
class ThreadPool {
public:
    explicit ThreadPool(int threads) {
        if (threads <= 0) threads = (int)std::max(1u, std::thread::hardware_concurrency());
        for (int i = 0; i < threads - 1; ++i) workers.emplace_back([this] { loop(); });
    }

    ~ThreadPool() {
        {
            std::lock_guard<std::mutex> l(m);
            stop = true;
        }
        cv.notify_all();
        for (auto& t : workers) t.join();
    }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    int size() const { return (int)workers.size() + 1; }

    // Appelle f(debut, fin) sur des tranches de [0, n). Retourne quand tout est fini.
    void parallelFor(int n, int chunk, std::function<void(int, int)> f) {
        if (n <= 0) return;
        if (workers.empty() || n <= chunk) {
            f(0, n);
            return;
        }
        {
            std::lock_guard<std::mutex> l(m);
            job = std::move(f);
            total = n;
            chunkSize = std::max(1, chunk);
            next.store(0, std::memory_order_relaxed);
            active = (int)workers.size();
            ++generation;
        }
        cv.notify_all();
        work();
        std::unique_lock<std::mutex> l(m);
        doneCv.wait(l, [&] { return active == 0; });
    }

private:
    void work() {
        for (;;) {
            int b = next.fetch_add(chunkSize, std::memory_order_relaxed);
            if (b >= total) break;
            job(b, std::min(total, b + chunkSize));
        }
    }

    void loop() {
        uint64_t seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [&] { return stop || generation != seen; });
                if (stop) return;
                seen = generation;
            }
            work();
            {
                std::lock_guard<std::mutex> l(m);
                if (--active == 0) doneCv.notify_one();
            }
        }
    }

    std::vector<std::thread> workers;
    std::mutex m;
    std::condition_variable cv, doneCv;
    std::function<void(int, int)> job;
    int total = 0, chunkSize = 64, active = 0;
    std::atomic<int> next{0};
    uint64_t generation = 0;
    bool stop = false;
};

} // namespace gen
