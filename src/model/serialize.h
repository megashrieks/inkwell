#pragma once
// JSON forms of documents, marks, slices and steps (inkwell-ts toJSON/fromJSON):
//   node   {"type":"paragraph","attrs":{...},"content":[...],"marks":[...]}, text {"type":"text","text":"..."}
//   mark   {"type":"link","attrs":{"href":"..."}}
//   slice  {"content":[...],"open_start":1,"open_end":1} (null when empty)
//   step   {"step":"replace","from":1,"to":3,"slice":{...},"structure":true}, "replace_around"
//          (+gap_from, gap_to, insert), "add_mark"/"remove_mark" {mark, from, to}, "add_node_mark"/
//          "remove_node_mark" {pos, mark}, "set_node_marks" {pos, marks}, "attr" {pos, attr, value},
//          "doc_attr" {attr, value}
// Attribute objects list every attribute of the type. Parsing treats input as untrusted: unknown
// types, invalid attributes, invalid content, empty text and bad positions return an error.
#include "model/state.h"

namespace iw::model {

void value_to_json(json::Writer& w, const Value& v);
Value value_from_json(const json::Value& v);

void mark_to_json(json::Writer& w, const Mark* mark);
void node_to_json(json::Writer& w, const Node* node);
// The children as an array.
void fragment_to_json(json::Writer& w, const Fragment& content);
void slice_to_json(json::Writer& w, const DocSlice& slice);
void step_to_json(json::Writer& w, const Step& step);
// Compact JSON text of a node.
String node_json(const Node* node);

MarkRef mark_from_json(const Schema* schema, const json::Value& v, const char** err = nullptr);
NodeRef node_from_json(const Schema* schema, const json::Value& v, const char** err = nullptr);
bool fragment_from_json(const Schema* schema, const json::Value& v, Fragment* out, const char** err = nullptr);
bool slice_from_json(const Schema* schema, const json::Value& v, DocSlice* out, const char** err = nullptr);
Step step_from_json(const Schema* schema, const json::Value& v, const char** err = nullptr);
// Parses JSON text into a node (the document need not outlive the call).
NodeRef node_from_json_text(const Schema* schema, Str text, const char** err = nullptr);

}  // namespace iw::model
