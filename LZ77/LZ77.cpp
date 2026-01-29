#include <iostream>
#include <vector>
#include <fstream>
#include <cstring>
#include <chrono>

using namespace std;

// 我的魔数——“我是奶龙”
// 魔数在文件压缩中较为重要，主要用于识别文件格式
// 如果文件开头没有这个魔数，说明该文件不是用我的方式压缩的文件
static const char* myMagic = "woshinailong";
static const size_t myMagicLen = sizeof(myMagic) - 1;

// 定义 LZ77 的 Token 结构体
struct Token {
    // LZ77 的基本单位： (distance, length, nextChar)
    unsigned short distance;

    //标准的deflate要求length是3到258,
    //但这样的话导致length需要用unsigned short存储，增加了空间开销
    //而且我们后面也要自己手搓哈夫曼编码，所以这里就限制length最大为255
    //最新进度：手搓失败，时间不够了，我放弃手搓deflate
    unsigned char length;
    unsigned char nextChar;
};

// LZ77 压缩参数
static const size_t WINDOW_SIZE = 32768;
static const size_t MIN_MATCH = 3;
static const size_t MAX_MATCH = 255;
//经验规定：哈希桶数 ≈ 滑动窗口大小
static const size_t HASH_BITS = 15;
static const size_t HASH_SIZE = 1 << HASH_BITS;
// 最大哈希链长度
// 为什么要搜索多个匹配？
// 因为有可能最近的匹配并不是最优的匹配或者存在哈希冲突
// 其中哈希冲突指的是：不同的字符串经过哈希函数计算后，得到相同的哈希值
static const size_t MAX_CHAIN = 6;

// LZ77 压缩类
class LZ77Compressor {
private:
    // 输入数据和输出 Token 列表
    vector<unsigned char> input;
    vector<Token> tokens;

    // 文件流
    ifstream fin;
    ofstream fout;

    // 原始文件大小，主要用于比较处理最后的边界情况，因为最后的nextChar可能是无效的
    size_t originalSize = 0;

    // prev[i] = 上一个同 hash 的位置，大小 = input.size()
    vector<size_t> prev;
    // head[h] = 最近位置，大小 = HASH_SIZE
    vector<size_t> head;

    // 哈希函数计算哈希值
    // 需要注意的是，一个哈希值可能对应多个三字节序列
    // 这也是我们为什么要用链表来处理哈希冲突的原因
    size_t hash3(size_t pos) {
        if (pos + 2 >= input.size()) return 0;
        return ((input[pos] << 8) ^ (input[pos + 1] << 4) ^ input[pos + 2]) & (HASH_SIZE - 1);
    }

public:
    // 构造函数，初始化文件流和数据结构
    LZ77Compressor(const string& inputFilePath, const string& outputFilePath) {
        // 以二进制方式打开输入文件
        fin.open(inputFilePath, ios::binary);
        // 检查文件是否成功打开
        if (!fin) {
            cerr << "Error: Cannot open input file: " << inputFilePath << endl;
            return;
        }
        // 读取整个文件存入 input
        input = vector<unsigned char>((istreambuf_iterator<char>(fin)), istreambuf_iterator<char>());
        fin.close();

        // 保存原始文件大小，用于判断最后一个Token的nextChar是否有效
        originalSize = input.size();

        // 以二进制方式创建输出文件
        fout.open(outputFilePath, ios::binary);
        if (!fout) {
            cerr << "Error: Cannot create output file: " << outputFilePath << endl;
            return;
        }

        // 初始化全局哈希链
        prev.assign(input.size(), 0);
        head.assign(HASH_SIZE, 0);
    }
    // 析构函数，关闭文件流
    ~LZ77Compressor() {
        if (fout.is_open()) fout.close();
    }

    // 进行 LZ77 压缩
    void compress() {
        // 输入数据大小
        size_t n = input.size();
        // 当前处理位置
        size_t pos = 0;

        while (pos < n) {
            // 重置最佳匹配
            unsigned short best_dist = 0;
            unsigned char best_len = 0;

            // 仅当剩余数据足够时才尝试查找匹配
            if (pos + MIN_MATCH <= n) {
                // 计算当前三字节的哈希值
                size_t h = hash3(pos);
                // 找到离当前位置最近的匹配位置
                size_t match_pos = head[h];

                // 遍历哈希链，寻找最佳匹配
                size_t chain = 0;
                while (match_pos != 0 && chain < MAX_CHAIN) {
                    // 超出窗口范围则停止搜索
                    if (pos - match_pos > WINDOW_SIZE) break;

                    // 计算匹配长度
                    size_t len = 0;
                    while (len < MAX_MATCH &&
                        pos + len < n &&
                        match_pos + len < pos &&
                        input[match_pos + len] == input[pos + len]) {
                        ++len;
                    }

                    // 更新最佳匹配
                    if (len > best_len) {
                        best_len = static_cast<unsigned char>(len);
                        best_dist = static_cast<unsigned short>(pos - match_pos);
                        if (best_len == MAX_MATCH) break;
                    }

                    // 继续沿链表向前搜索
                    match_pos = prev[match_pos];
                    ++chain;
                }

                // 更新哈希链表
                prev[pos] = head[h];
                head[h] = pos;
            }

            // 输出 Token
            if (best_len >= MIN_MATCH) {
                // 仅当有下一个字节时才添加 nextChar
                if (pos + best_len < n) {
                    tokens.push_back({ best_dist, best_len, input[pos + best_len] });
                    pos += best_len + 1;
                }
                else {
                    // 文件末尾恰好结束于匹配
                    tokens.push_back({ best_dist, best_len, 0 });
                    pos += best_len;
                }
            }
            else {
                // 无匹配，输出单个字符
                tokens.push_back({ 0, 0, input[pos] });
                if (pos + 2 < n) {
                    size_t h = hash3(pos);
                    prev[pos] = head[h];
                    head[h] = pos;
                }
                ++pos;
            }
        }
    }

    // 写入压缩后的 Token 数据到输出文件
    void writeTokens() {
        // 先写入魔数
        fout.write(myMagic, myMagicLen);

        // 再写入原始文件大小
        fout.write(reinterpret_cast<const char*>(&originalSize), sizeof(originalSize));

        // 最后写入所有的 Token
        for (const auto& token : tokens) {
            fout.write(reinterpret_cast<const char*>(&token.distance), 2);
            fout.write(reinterpret_cast<const char*>(&token.length), 1);
            fout.write(reinterpret_cast<const char*>(&token.nextChar), 1);
        }
    }
};

class LZ77Decompressor {
private:
    // 输入 Token 列表和输出数据
    vector<Token> tokens;
    vector<unsigned char> output;

    // 文件流
    ifstream fin;
    ofstream fout;

    // 原始文件大小，防止解压后多余字节
    size_t originalSize = 0;

public:
    // 构造函数，初始化文件流并读取 Token 数据
    LZ77Decompressor(const string& inputFilePath, const string& outputFilePath) {
        // 打开输入文件
        fin.open(inputFilePath, ios::binary);
        if (!fin) {
            cerr << "Error: Cannot open input file: " << inputFilePath << endl;
            return;
        }

        // 读取并验证魔数
        char magicBuffer[myMagicLen + 1] = { 0 };
        fin.read(magicBuffer, myMagicLen);
        if (strcmp(magicBuffer, myMagic) != 0) {
            cerr << "Error: Magic number mismatch! Cannot decompress." << endl;
            return;
        }

        // 读取原始文件大小，用于修正输出大小
        fin.read(reinterpret_cast<char*>(&originalSize), sizeof(originalSize));

        // 读取所有 Token
        Token token;
        while (fin.read(reinterpret_cast<char*>(&token.distance), sizeof(token.distance))) {
            fin.read(reinterpret_cast<char*>(&token.length), sizeof(token.length));
            fin.read(reinterpret_cast<char*>(&token.nextChar), sizeof(token.nextChar));
            tokens.push_back(token);
        }
        fin.close();

        // 创建并打开输出文件
        fout.open(outputFilePath, ios::binary);
        if (!fout) {
            cerr << "Error: Cannot open output file: " << outputFilePath << endl;
            return;
        }
    }

    // 析构函数，关闭文件流
    ~LZ77Decompressor() {
        if (fout.is_open()) {
            fout.close();
        }
    }

    //相比压缩，解压就很简单了
    void decompress() {
        // 处理每个 Token
        for (const auto& token : tokens) {
            // 复制匹配字符串
            if (token.length > 0) {
                size_t start = output.size() - token.distance;
                for (size_t i = 0; i < token.length; ++i) {
                    output.push_back(output[start + i]);
                }
            }
            // 添加下一个字符
            output.push_back(token.nextChar);
        }

        // 修正输出大小，防止多余字节，一般只会多一个0x00
        // 其实主要是因为最后一个nextChar可能是无效的
        if (output.size() > originalSize) {
            output.resize(originalSize);
        }
    }

    // 写入解压后的数据到输出文件
    void writeOutput() {
        fout.write(reinterpret_cast<const char*>(output.data()), output.size());
    }
};

class compareFiles {
private:
    // 文件流
    ifstream fin1;
    ifstream fin2;
public:
    // 构造函数，初始化文件流
    compareFiles(const string& file1, const string& file2) {
        fin1.open(file1, ios::binary | ios::ate);
        fin2.open(file2, ios::binary | ios::ate);
        if (!fin1 || !fin2) {
            cerr << "Error: Cannot open comparison files!" << endl;
        }
    }

    // 析构函数，关闭文件流
    ~compareFiles() {
        if (fin1.is_open()) fin1.close();
        if (fin2.is_open()) fin2.close();
    }

    // 比较两个文件的大小
    void compare() {
        // 原始文件大小
        auto size1 = fin1.tellg();
        // 先无损压缩再解压后的文件大小
        auto size2 = fin2.tellg();

        cout << "Original file size: " << size1 << " bytes" << endl;
        cout << "File size after lossless compression and decompression: " << size2 << " bytes" << endl;

        if (size1 == size2) {
            cout << "File sizes match. Basic verification passed." << endl;
        }
        else {
            cout << "Warning: File sizes differ! Content may be corrupted." << endl;
        }
    }
};

int main(int argc, char* argv[]) {
    if (argc != 4) {
        cerr << "Please use: " << argv[0] << " <input_file> <output_file> <zip|unzip>" << endl;
        return 1;
    }

    // 开始计时
    auto start = std::chrono::high_resolution_clock::now();

    string inputFilePath = argv[1];
    string outputFilePath = argv[2];
    string mode = argv[3];

    if (mode == "zip") {
        LZ77Compressor compressor(inputFilePath, outputFilePath);
        compressor.compress();
        compressor.writeTokens();
    }
    else if (mode == "unzip") {
        LZ77Decompressor decompressor(inputFilePath, outputFilePath);
        decompressor.decompress();
        decompressor.writeOutput();
    }
    else if (mode == "compare") {
        compareFiles comparer(inputFilePath, outputFilePath);
        comparer.compare();
    }
    else {
        cerr << "Error: Unknown mode: " << mode << ". Please use 'zip' or 'unzip'." << endl;
        return 1;
    }

    // 结束计时
    auto end = std::chrono::high_resolution_clock::now();

    // 计算耗时（单位：秒）
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    double seconds = duration.count() / 1000.0;

    cout << "Operation completed, took " << seconds << " seconds." << endl;

    // 如果超时 15 秒，给出警告
    if (seconds > 15.0) {
        cerr << "Warning: Operation took longer than 15 seconds, which may indicate suboptimal performance." << endl;
    }
    return 0;
}