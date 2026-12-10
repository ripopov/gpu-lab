#include "hip-check.hpp"

#include <array>
#include <iostream>
#include <numeric>

constexpr int threads = 128;

__global__ void block_sum(const int* input, int* sums)
{
    __shared__ int values[threads];
    const unsigned tid = threadIdx.x;
    values[tid] = input[blockIdx.x * blockDim.x + tid];
    __syncthreads();

    if (tid == 0) {
        int sum = 0;
        for (int value : values) {
            sum += value;
        }
        sums[blockIdx.x] = sum;
    }
}

int main()
{
    constexpr int blocks = 4;
    std::array<int, blocks * threads> input;
    std::array<int, blocks> sums;
    std::iota(input.begin(), input.end(), 1);

    int *device_input, *device_sums;
    check(hipMalloc(&device_input, sizeof(input)));
    check(hipMalloc(&device_sums, sizeof(sums)));
    check(hipMemcpy(device_input, input.data(), sizeof(input), hipMemcpyHostToDevice));

    block_sum<<<blocks, threads>>>(device_input, device_sums);
    check(hipGetLastError());
    check(hipDeviceSynchronize());
    check(hipMemcpy(sums.data(), device_sums, sizeof(sums), hipMemcpyDeviceToHost));
    check(hipFree(device_input));
    check(hipFree(device_sums));

    for (int block = 0; block < blocks; ++block) {
        const auto first = input.begin() + block * threads;
        const int expected = std::accumulate(first, first + threads, 0);
        if (sums[block] != expected) {
            std::cerr << "hip-lds: FAIL at block " << block << ": expected "
                      << expected << ", got " << sums[block] << '\n';
            return 1;
        }
        std::cout << "block " << block << ": " << sums[block] << '\n';
    }
    std::cout << "hip-lds: PASS\n";
}
