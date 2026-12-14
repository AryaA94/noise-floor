#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include "noisefloor/bank.hpp"

using namespace noisefloor;
using Catch::Matchers::ContainsSubstring;

namespace {

const char* kGates =
    "# a comment\n"
    "course T1 | Test Course\n"
    "\n"
    "prompt t-gates | Name a gate.\n"
    "note NAND is universal.\n"
    "answer 50 | NAND | nand gate\n"
    "answer 20 | NOR\n"
    "answer 10 | XOR | exclusive or\n"
    "answer 10 | XNOR | exclusive nor\n"
    "answer 5 | buffer\n"
    "answer 5 | inverter | not\n";

// What a bank error says, for checking the line number and message.
std::string error_of(const std::string& text) {
    try {
        parse_bank(text, "t.bank");
    } catch (const BankError& e) {
        return e.what();
    }
    return "(no error)";
}

std::string six_answers() {
    return "answer 1 | a1\nanswer 1 | a2\nanswer 1 | a3\nanswer 1 | a4\nanswer 1 | a5\nanswer 1 | a6\n";
}

}  // namespace

TEST_CASE("parse_bank reads a course, its prompts and normalized aliases", "[bank]") {
    Course c = parse_bank(kGates);
    REQUIRE(c.code == "T1");
    REQUIRE(c.title == "Test Course");
    REQUIRE(c.prompts.size() == 1);

    const Prompt& p = c.prompts[0];
    REQUIRE(p.id == "t-gates");
    REQUIRE(p.course_code == "T1");
    REQUIRE(p.text == "Name a gate.");
    REQUIRE(p.note == "NAND is universal.");
    REQUIRE(p.answers.size() == 6);
    REQUIRE(p.total_weight() == 100);
    REQUIRE(p.answers[0].display == "NAND");
    REQUIRE(p.answers[0].id() == "nand");
    REQUIRE(p.answers[0].aliases == std::vector<std::string>{"nand", "nand gate"});
    REQUIRE(p.answers[0].weight == 50);
}

TEST_CASE("parse_bank reports errors with their line number", "[bank]") {
    std::string head = "course T1 | Test\nprompt p1 | Q?\n";  // prompt is line 2

    REQUIRE_THAT(error_of(head + "answer 1 | K-map | k map\n" + six_answers()),
                 ContainsSubstring("t.bank:3:") && ContainsSubstring("already used by 'K-map'"));
    REQUIRE_THAT(error_of(head + "answer 1 | x\nanswer 1 | X\n" + six_answers()),
                 ContainsSubstring("t.bank:4:") && ContainsSubstring("already used"));
    REQUIRE_THAT(error_of(head + "answer 3x | a\n"), ContainsSubstring("t.bank:3:") && ContainsSubstring("whole number"));
    REQUIRE_THAT(error_of(head + "answer 0 | a\n"), ContainsSubstring("positive"));
    REQUIRE_THAT(error_of(head + "answer 1 | a | \n"), ContainsSubstring("empty alias"));
    REQUIRE_THAT(error_of(head + "answer 1\n"), ContainsSubstring("expected 'answer"));
    REQUIRE_THAT(error_of(head + "answr 1 | a\n"), ContainsSubstring("unknown keyword 'answr'"));
    REQUIRE_THAT(error_of(head + "answer 1 | a\n"), ContainsSubstring("t.bank:2:") && ContainsSubstring("needs at least 6"));
    REQUIRE_THAT(error_of(head + "note x\nnote y\n"), ContainsSubstring("t.bank:4:") && ContainsSubstring("already has a note"));

    REQUIRE_THAT(error_of("prompt p1 | Q?\n"), ContainsSubstring("t.bank:1:") && ContainsSubstring("before 'course'"));
    REQUIRE_THAT(error_of("course T1 | Test\nanswer 1 | a\n"), ContainsSubstring("before any 'prompt'"));
    REQUIRE_THAT(error_of("course T1 | Test\ncourse T2 | Again\n"), ContainsSubstring("appears twice"));
    REQUIRE_THAT(error_of("course T1\n"), ContainsSubstring("expected 'course"));
    REQUIRE_THAT(error_of("course T1 | Test\nprompt my id | Q?\n"), ContainsSubstring("contains whitespace"));
    REQUIRE_THAT(error_of("course T1 | Test\n"), ContainsSubstring("no prompts"));
    REQUIRE_THAT(error_of("# empty\n"), ContainsSubstring("no 'course' line"));
}

TEST_CASE("parse_bank checks a prompt's answer count when the next prompt starts", "[bank]") {
    std::string text = "course T1 | Test\nprompt p1 | Q?\nanswer 1 | a\nprompt p2 | Q2?\n" + six_answers();
    REQUIRE_THAT(error_of(text), ContainsSubstring("t.bank:2:") && ContainsSubstring("'p1' has 1 answers"));
}

TEST_CASE("aliases only clash within one prompt", "[bank]") {
    std::string text = "course T1 | Test\nprompt p1 | Q?\n" + six_answers() + "prompt p2 | Q2?\n" + six_answers();
    REQUIRE(parse_bank(text).prompts.size() == 2);
}

TEST_CASE("match_answer: exact matches ignore case and punctuation", "[bank][match]") {
    const Prompt p = parse_bank(kGates).prompts[0];
    auto m = match_answer(p, "Exclusive-OR");
    REQUIRE(m.kind == Match::Kind::Exact);
    REQUIRE(p.answers[m.answer].display == "XOR");
    REQUIRE(match_answer(p, " NAND  Gate ").kind == Match::Kind::Exact);
}

TEST_CASE("match_answer forgives small typos in long enough words", "[bank][match]") {
    const Prompt p = parse_bank(kGates).prompts[0];

    // 1 swap from "exclusive or"; 2 from "exclusive nor". Both are within the
    // 12-13 letter budget of 2, but the closer one wins.
    auto m = match_answer(p, "exlcusive or");
    REQUIRE(m.kind == Match::Kind::Typo);
    REQUIRE(p.answers[m.answer].display == "XOR");

    m = match_answer(p, "inverer");  // 7 letters: budget 1
    REQUIRE(m.kind == Match::Kind::Typo);
    REQUIRE(p.answers[m.answer].display == "inverter");

    // Under 5 letters: exact only, so "nad" is not NAND (or anything else).
    REQUIRE(match_answer(p, "nad").kind == Match::Kind::None);
    REQUIRE(match_answer(p, "transistor").kind == Match::Kind::None);
    REQUIRE(match_answer(p, "").kind == Match::Kind::None);
    REQUIRE(match_answer(p, "  !! ").kind == Match::Kind::None);
}

TEST_CASE("match_answer refuses to guess between two equally close answers", "[bank][match]") {
    const Prompt p = parse_bank(kGates).prompts[0];
    // One insertion from "exclusive or", one substitution from "exclusive nor".
    auto m = match_answer(p, "exclusive xor");
    REQUIRE(m.kind == Match::Kind::Ambiguous);
    REQUIRE(m.candidates == std::vector<std::size_t>{2, 3});
}

TEST_CASE("load_bank_dir sorts by course code and rejects duplicate ids", "[bank]") {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "noisefloor_test_banks";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto write = [&](const std::string& name, const std::string& text) { std::ofstream(dir / name) << text; };

    write("b.bank", "course AAA | First\nprompt p1 | Q?\n" + six_answers());
    write("a.bank", "course ZZZ | Last\nprompt p2 | Q?\n" + six_answers());
    write("notes.txt", "not a bank");
    auto courses = load_bank_dir(dir);
    REQUIRE(courses.size() == 2);
    REQUIRE(courses[0].code == "AAA");
    REQUIRE(courses[1].code == "ZZZ");

    write("c.bank", "course CCC | Dup\nprompt p1 | Q?\n" + six_answers());
    REQUIRE_THROWS_WITH(load_bank_dir(dir), ContainsSubstring("prompt id 'p1' is used twice"));

    write("c.bank", "course AAA | Dup\nprompt p3 | Q?\n" + six_answers());
    REQUIRE_THROWS_WITH(load_bank_dir(dir), ContainsSubstring("course code AAA"));

    fs::remove_all(dir);
    REQUIRE_THROWS_WITH(load_bank_dir(dir), ContainsSubstring("not found"));
}
