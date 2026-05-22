// A small SQL tokenizer that produces token spans suitable for syntax
// highlighting. Not intended to validate SQL — it accepts anything and only
// classifies bytes by visible token type.
#pragma once

#include <string>
#include <vector>

namespace pancakes::db {

enum class TokenKind {
    Whitespace,
    Comment,
    Keyword,
    Identifier,
    Number,
    String,
    Operator,
    Punctuation,
    Unknown,
};

struct Token {
    TokenKind kind;
    size_t    start;   // byte offset
    size_t    end;     // byte offset (exclusive)
};

// Tokenize an entire string. Tokens cover every byte and never overlap.
std::vector<Token> tokenize_sql(const std::string& src);

bool is_sql_keyword(const std::string& word);

// Splits a SQL document into individual statements separated by `;`. Honors
// quoted strings and comments so semicolons inside literals are not mistaken
// for delimiters. Returns byte ranges into `src`.
struct StatementRange {
    size_t start;
    size_t end;
};
std::vector<StatementRange> split_statements(const std::string& src);

}  // namespace pancakes::db
