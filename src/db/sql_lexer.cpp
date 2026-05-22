#include "sql_lexer.h"

#include <cctype>
#include <unordered_set>

namespace pancakes::db {

namespace {

const std::unordered_set<std::string>& keywords() {
    // Big-but-not-exhaustive set; covers ANSI SQL plus common dialect extras.
    static const std::unordered_set<std::string> kw = {
        "ABORT","ACTION","ADD","AFTER","ALL","ALTER","ANALYZE","AND","AS","ASC",
        "ATTACH","AUTOINCREMENT","BEFORE","BEGIN","BETWEEN","BIGINT","BINARY",
        "BLOB","BOOL","BOOLEAN","BY","CASCADE","CASE","CAST","CHAR","CHARACTER",
        "CHECK","COLLATE","COLUMN","COMMIT","CONFLICT","CONSTRAINT","CREATE",
        "CROSS","CURRENT","CURRENT_DATE","CURRENT_TIME","CURRENT_TIMESTAMP",
        "DATABASE","DATE","DATETIME","DECIMAL","DECLARE","DEFAULT","DEFERRABLE",
        "DEFERRED","DELETE","DESC","DESCRIBE","DETACH","DISTINCT","DOUBLE","DROP",
        "EACH","ELSE","END","ENUM","ESCAPE","EXCEPT","EXCLUSIVE","EXISTS",
        "EXPLAIN","FAIL","FALSE","FETCH","FIRST","FLOAT","FOR","FOREIGN","FROM",
        "FULL","GENERATED","GLOB","GROUP","HAVING","IF","IGNORE","IMMEDIATE",
        "IN","INDEX","INDEXED","INITIALLY","INNER","INSERT","INSTEAD","INT",
        "INT2","INT8","INTEGER","INTERSECT","INTERVAL","INTO","IS","ISNULL",
        "JOIN","KEY","LAST","LEFT","LIKE","LIMIT","MATCH","NATURAL","NO","NOT",
        "NOTHING","NOTNULL","NULL","NULLS","NUMERIC","OF","OFFSET","ON","OR",
        "ORDER","OUTER","OVER","PARTITION","PLAN","PRAGMA","PRIMARY","QUERY",
        "RAISE","RANGE","REAL","RECURSIVE","REFERENCES","REGEXP","REINDEX",
        "RELEASE","RENAME","REPLACE","RESTRICT","RETURNING","RIGHT","ROLLBACK",
        "ROW","ROWS","SAVEPOINT","SCHEMA","SELECT","SERIAL","SET","SMALLINT",
        "SOME","TABLE","TEMP","TEMPORARY","TEXT","THEN","TIME","TIMESTAMP","TINYINT",
        "TO","TRANSACTION","TRIGGER","TRUE","TYPE","UNION","UNIQUE","UNKNOWN",
        "UPDATE","USING","VACUUM","VALUES","VARCHAR","VIEW","VIRTUAL","WHEN",
        "WHERE","WINDOW","WITH","WITHOUT",
    };
    return kw;
}

bool is_id_start(char c) {
    return std::isalpha((unsigned char)c) || c == '_';
}
bool is_id_cont(char c) {
    return std::isalnum((unsigned char)c) || c == '_';
}
bool is_op_char(char c) {
    return c == '+' || c == '-' || c == '*' || c == '/' || c == '%' ||
           c == '<' || c == '>' || c == '=' || c == '!' || c == '|' ||
           c == '&' || c == '^' || c == '~';
}

}  // namespace

bool is_sql_keyword(const std::string& word) {
    std::string upper;
    upper.reserve(word.size());
    for (char c : word) upper += (char)std::toupper((unsigned char)c);
    return keywords().count(upper) > 0;
}

std::vector<Token> tokenize_sql(const std::string& src) {
    std::vector<Token> out;
    size_t i = 0;
    while (i < src.size()) {
        char c = src[i];
        size_t start = i;

        if (std::isspace((unsigned char)c)) {
            while (i < src.size() && std::isspace((unsigned char)src[i])) ++i;
            out.push_back({TokenKind::Whitespace, start, i});
            continue;
        }

        if (c == '-' && i + 1 < src.size() && src[i + 1] == '-') {
            while (i < src.size() && src[i] != '\n') ++i;
            out.push_back({TokenKind::Comment, start, i});
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            if (i + 1 < src.size()) i += 2;
            else i = src.size();
            out.push_back({TokenKind::Comment, start, i});
            continue;
        }

        if (c == '\'' || c == '"' || c == '`') {
            char quote = c;
            ++i;
            while (i < src.size()) {
                if (src[i] == quote) {
                    if (i + 1 < src.size() && src[i + 1] == quote) {
                        i += 2;  // doubled-quote escape
                        continue;
                    }
                    ++i;
                    break;
                }
                if (src[i] == '\\' && i + 1 < src.size()) i += 2;
                else ++i;
            }
            // A double-quoted thing in SQL is technically an identifier, but
            // for highlighting we treat both single and double quotes as
            // strings — close enough for the editor's needs.
            out.push_back({quote == '"' ? TokenKind::Identifier : TokenKind::String,
                           start, i});
            continue;
        }

        if (std::isdigit((unsigned char)c) ||
            (c == '.' && i + 1 < src.size() && std::isdigit((unsigned char)src[i + 1]))) {
            while (i < src.size() && (std::isdigit((unsigned char)src[i]) ||
                                       src[i] == '.' || src[i] == 'e' ||
                                       src[i] == 'E')) ++i;
            out.push_back({TokenKind::Number, start, i});
            continue;
        }

        if (is_id_start(c)) {
            while (i < src.size() && is_id_cont(src[i])) ++i;
            std::string word = src.substr(start, i - start);
            out.push_back({is_sql_keyword(word) ? TokenKind::Keyword
                                                : TokenKind::Identifier,
                           start, i});
            continue;
        }

        if (is_op_char(c)) {
            while (i < src.size() && is_op_char(src[i])) ++i;
            out.push_back({TokenKind::Operator, start, i});
            continue;
        }

        if (c == '(' || c == ')' || c == ',' || c == ';' || c == '.' ||
            c == '[' || c == ']' || c == '{' || c == '}') {
            ++i;
            out.push_back({TokenKind::Punctuation, start, i});
            continue;
        }

        ++i;
        out.push_back({TokenKind::Unknown, start, i});
    }
    return out;
}

std::vector<StatementRange> split_statements(const std::string& src) {
    std::vector<StatementRange> out;
    size_t i = 0;
    size_t stmt_start = 0;
    auto skip_string = [&](char quote) {
        ++i;
        while (i < src.size()) {
            if (src[i] == quote) {
                if (i + 1 < src.size() && src[i + 1] == quote) i += 2;
                else { ++i; return; }
            } else if (src[i] == '\\' && i + 1 < src.size()) {
                i += 2;
            } else {
                ++i;
            }
        }
    };
    while (i < src.size()) {
        char c = src[i];
        if (c == '\'' || c == '"' || c == '`') {
            skip_string(c);
            continue;
        }
        if (c == '-' && i + 1 < src.size() && src[i + 1] == '-') {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            if (i + 1 < src.size()) i += 2;
            continue;
        }
        if (c == ';') {
            out.push_back({stmt_start, i});
            ++i;
            stmt_start = i;
            continue;
        }
        ++i;
    }
    if (stmt_start < src.size()) out.push_back({stmt_start, src.size()});
    return out;
}

}  // namespace pancakes::db
