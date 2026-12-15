#ifndef RANDOMNATIVE_H
#define RANDOMNATIVE_H
#include <cstdint>
#include <random>

namespace bytevite::random {

    class Generator {
    public:
        Generator() : mGen(mDevice()) {}

        Generator(long long seed) : mGen(static_cast<std::uint64_t>(seed)) {}

        void reseed(long long s) {
            mGen.seed(static_cast<std::uint64_t>(s));
        }

        long long nextIntMax(long long max) {
            if (max <= 0) {
                return 0;
            }
            std::uniform_int_distribution<long long> dist(0, max - 1);
            return dist(mGen);
        }

        long long nextIntRange(long long min, long long max) {
            if (max <= min) {
                return min;
            }
            std::uniform_int_distribution<long long> dist(min, max - 1);
            return dist(mGen);
        }

        double nextFloat0() {
            std::uniform_real_distribution<double> dist(0.0, 1.0);
            return dist(mGen);
        }

        double nextFloatMax(double max) {
            std::uniform_real_distribution<double> dist(0.0, max);
            return dist(mGen);
        }

        double nextFloatRange(double min, double max) {
            std::uniform_real_distribution<double> dist(min, max);
            return dist(mGen);
        }

        bool nextBool0() {
            std::bernoulli_distribution dist(0.5);
            return dist(mGen);
        }

        bool nextBoolP(double p) {
            std::bernoulli_distribution dist(p);
            return dist(mGen);
        }

    private:
        std::random_device mDevice;
        std::mt19937_64 mGen;
    };

    inline Generator& DefaultGen() {
        static Generator g;
        return g;
    }

    inline void seed(long long s) {
        DefaultGen().reseed(s);
    }

    inline long long randInt(long long max) {
        return DefaultGen().nextIntMax(max);
    }

    inline long long randInt(long long min, long long max) {
        return DefaultGen().nextIntRange(min, max);
    }

    inline double randFloat() {
        return DefaultGen().nextFloat0();
    }

    inline double randFloat(double max) {
        return DefaultGen().nextFloatMax(max);
    }

    inline double randFloat(double min, double max) {
        return DefaultGen().nextFloatRange(min, max);
    }

    inline bool randBool() {
        return DefaultGen().nextBool0();
    }

    inline bool randBool(double p) {
        return DefaultGen().nextBoolP(p);
    }

}  // namespace bytevite::random

#endif // !RANDOMNATIVE_H
