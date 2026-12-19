#include "../src/web-design.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set(struct evkeyvalq *headers, const char *name, const char *value) {
    evhttp_remove_header(headers, name);
    assert(evhttp_add_header(headers, name, value) == 0);
}

static void check_preview(struct evkeyvalq *headers, const uint8_t *source, size_t size) {
    struct evbuffer *body = evbuffer_new();
    WebPlan plan;
    char err[256];
    assert(body);
    if (web_design_preview(headers, source, size, body, &plan, err)) {
        fprintf(stderr, "%s\n", err);
        exit(1);
    }
    assert(plan.seconds > 0 && strstr(plan.gcode, "G1"));
    assert(evbuffer_add(body, "", 1) == 0);
    const char *preview = (const char *)evbuffer_pullup(body, -1);
    assert(preview && strstr(preview, "<svg") && strstr(preview, " d=\"M"));
    assert(!strstr(preview, "onclick") && !strstr(preview, "<script"));
    free(plan.gcode);
    evbuffer_free(body);
}

static void check_bitmap(struct evkeyvalq *headers, const char *path) {
    FILE *file = fopen(path, "rb");
    assert(file);
    assert(fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    assert(size > 0);
    rewind(file);
    uint8_t *bytes = malloc((size_t)size);
    assert(bytes && fread(bytes, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    check_preview(headers, bytes, (size_t)size);
    free(bytes);
}

int main(void) {
    static const uint8_t svg[] =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"100\">"
        "<rect x=\"2\" y=\"2\" width=\"96\" height=\"96\" onclick=\"noop()\"/></svg>";
    struct evhttp_request *request = evhttp_request_new(NULL, NULL);
    assert(request);
    struct evkeyvalq *headers = evhttp_request_get_input_headers(request);
    set(headers, "X-Mesa-Format", "svg");
    set(headers, "X-Mesa-Operation", "cut");
    set(headers, "X-Mesa-X", "216");
    set(headers, "X-Mesa-Y", "169.5");
    set(headers, "X-Mesa-Width", "40");
    set(headers, "X-Mesa-Rotation", "0");
    set(headers, "X-Mesa-Thickness", "1");
    set(headers, "X-Mesa-Power", "20");
    set(headers, "X-Mesa-Speed", "40");
    set(headers, "X-Mesa-Passes", "1");
    check_preview(headers, svg, sizeof svg - 1);
    struct evbuffer *body = evbuffer_new();
    assert(body);
    WebPlan plan;
    char err[256];
    set(headers, "X-Mesa-X", "1");
    assert(web_design_preview(headers, svg, sizeof svg - 1, body, &plan, err) != 0);
    assert(evbuffer_get_length(body) == 0);
    set(headers, "X-Mesa-X", "216");
    set(headers, "X-Mesa-Power", "nan");
    assert(web_design_preview(headers, svg, sizeof svg - 1, body, &plan, err) != 0);
    set(headers, "X-Mesa-Power", "20");
    set(headers, "X-Mesa-Format", "image");
    assert(web_design_preview(headers, svg, sizeof svg - 1, body, &plan, err) != 0);
    set(headers, "X-Mesa-Operation", "engrave");
    set(headers, "X-Mesa-Method", "threshold");
    set(headers, "X-Mesa-Threshold", "180");
    set(headers, "X-Mesa-Pitch", "0.4");
    check_bitmap(headers, "tests/data/prueba.png");
    check_bitmap(headers, "tests/data/table_small.jpg");
    evbuffer_free(body);
    evhttp_request_free(request);
    puts("test_web_design: SVG, PNG, JPG y límites OK");
    return 0;
}
