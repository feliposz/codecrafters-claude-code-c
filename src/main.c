#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <curl/curl.h>
#include <cjson/cJSON.h>

struct response_buf {
    char *data;
    size_t size;
};

static size_t curl_write_response(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t total = size * nmemb;
    struct response_buf *buf = (struct response_buf *)userp;
    char *tmp = realloc(buf->data, buf->size + total + 1);
    if (!tmp) return 0;
    buf->data = tmp;
    memcpy(buf->data + buf->size, contents, total);
    buf->size += total;
    buf->data[buf->size] = '\0';
    return total;
}

void die(char *msg) {
    perror(msg);
    exit(EXIT_FAILURE);
}

cJSON *getReadToolDefinition() {
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON *function = cJSON_AddObjectToObject(tool, "function");
    cJSON_AddStringToObject(function, "name", "Read");
    cJSON_AddStringToObject(function, "description", "Read and return the contents of a file");
    cJSON *parameters = cJSON_AddObjectToObject(function, "parameters");
    cJSON_AddStringToObject(parameters, "type", "object");
    cJSON *properties = cJSON_AddObjectToObject(parameters, "properties");
    cJSON *file_path = cJSON_AddObjectToObject(properties, "file_path");
    cJSON_AddStringToObject(file_path, "type", "string");
    cJSON_AddStringToObject(file_path, "description", "The path to the file to read");
    cJSON *required = cJSON_AddArrayToObject(parameters, "required");
    cJSON_AddItemToArray(required, cJSON_CreateString("file_path"));
    return tool;
}

cJSON *getWriteToolDefinition() {
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON *function = cJSON_AddObjectToObject(tool, "function");
    cJSON_AddStringToObject(function, "name", "Write");
    cJSON_AddStringToObject(function, "description", "Write content to a file");
    cJSON *parameters = cJSON_AddObjectToObject(function, "parameters");
    cJSON_AddStringToObject(parameters, "type", "object");
    cJSON *properties = cJSON_AddObjectToObject(parameters, "properties");
    cJSON *file_path = cJSON_AddObjectToObject(properties, "file_path");
    cJSON_AddStringToObject(file_path, "type", "string");
    cJSON_AddStringToObject(file_path, "description", "The path of the file to write to");
    cJSON *content = cJSON_AddObjectToObject(properties, "content");
    cJSON_AddStringToObject(content, "type", "string");
    cJSON_AddStringToObject(content, "description", "The content to write to the file");
    cJSON *required = cJSON_AddArrayToObject(parameters, "required");
    cJSON_AddItemToArray(required, cJSON_CreateString("file_path"));
    cJSON_AddItemToArray(required, cJSON_CreateString("content"));
    return tool;
}

cJSON *getBashToolDefinition() {
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON *function = cJSON_AddObjectToObject(tool, "function");
    cJSON_AddStringToObject(function, "name", "Bash");
    cJSON_AddStringToObject(function, "description", "Execute a shell command");
    cJSON *parameters = cJSON_AddObjectToObject(function, "parameters");
    cJSON_AddStringToObject(parameters, "type", "object");
    cJSON *properties = cJSON_AddObjectToObject(parameters, "properties");
    cJSON *command = cJSON_AddObjectToObject(properties, "command");
    cJSON_AddStringToObject(command, "type", "string");
    cJSON_AddStringToObject(command, "description", "The command to execute");
    cJSON *required = cJSON_AddArrayToObject(parameters, "required");
    cJSON_AddItemToArray(required, cJSON_CreateString("command"));
    return tool;
}

char *handleReadTool(char *file_path) {
    FILE *fp = fopen(file_path, "r");
    if (!fp) die("fopen");
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buffer = malloc(size + 1);
    if (!buffer) die("malloc");
    fread(buffer, 1, size, fp);
    fclose(fp);
    buffer[size] = '\0';
    return buffer;
}

void handleWriteTool(char *file_path, char *contents) {
    FILE *fp = fopen(file_path, "w");
    if (!fp) die("fopen");
    size_t size = strlen(contents);
    fwrite(contents, 1, size, fp);
    fclose(fp);
}

#define MIN_CAPACITY 1024

char *handleBashTool(char *command) {
    FILE *fp = popen(command, "r");
    size_t capacity = MIN_CAPACITY;
    size_t size = 0;
    char *buffer = realloc(NULL, capacity + 1);
    if (!buffer) die("realloc");
    while (!feof(fp)) {
        if (capacity - size <= MIN_CAPACITY) {
            capacity += capacity / 2;
            buffer = realloc(buffer, capacity + 1);
            if (!buffer) die("realloc");
        }
        size_t bytes_read = fread(buffer + size, 1, capacity - size, fp);
        size += bytes_read;
    }
    pclose(fp);
    buffer[size] = '\0';
    return buffer;
}

int main(int argc, char *argv[]) {
    const char *prompt = NULL;
    if (getopt(argc, argv, "p:") == 'p') prompt = optarg;
    if (!prompt) {
        fprintf(stderr, "error: -p flag is required\n");
        return 1;
    }

    const char *api_key = getenv("OPENROUTER_API_KEY");
    const char *base_url = getenv("OPENROUTER_BASE_URL");
    if (!base_url || !*base_url) base_url = "https://openrouter.ai/api/v1";
    if (!api_key || !*api_key) {
        fprintf(stderr, "OPENROUTER_API_KEY is not set\n");
        return 1;
    }

    cJSON *messages = cJSON_CreateArray();
    cJSON *msg_prompt = cJSON_CreateObject();
    cJSON_AddStringToObject(msg_prompt, "role", "user");
    cJSON_AddStringToObject(msg_prompt, "content", prompt);
    cJSON_AddItemToArray(messages, msg_prompt);

    cJSON *tools = cJSON_CreateArray();
    cJSON_AddItemToArray(tools, getReadToolDefinition());
    cJSON_AddItemToArray(tools, getWriteToolDefinition());
    cJSON_AddItemToArray(tools, getBashToolDefinition());

    while (true) {
        cJSON *req = cJSON_CreateObject();
        cJSON_AddStringToObject(req, "model", "anthropic/claude-haiku-4.5");

        // add as a reference, because we are keeping messages betwen calls
        cJSON_AddItemReferenceToObject(req, "messages", messages);
        cJSON_AddItemReferenceToObject(req, "tools", tools);

        char *body = cJSON_PrintUnformatted(req);
        cJSON_Delete(req);

        char url[512];
        snprintf(url, sizeof(url), "%s/chat/completions", base_url);

        char auth_header[512];
        snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", api_key);

        curl_global_init(CURL_GLOBAL_DEFAULT);
        CURL *curl = curl_easy_init();
        struct response_buf resp = {NULL, 0};
        struct curl_slist *headers = NULL;
        headers = curl_slist_append(headers, "Content-Type: application/json");
        headers = curl_slist_append(headers, auth_header);

        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_response);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);

        CURLcode res = curl_easy_perform(curl);

        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        curl_global_cleanup();
        free(body);

        if (res != CURLE_OK) {
            fprintf(stderr, "curl error: %s\n", curl_easy_strerror(res));
            free(resp.data);
            return 1;
        }

        cJSON *json = cJSON_Parse(resp.data);
        free(resp.data);
        if (!json) {
            fprintf(stderr, "Failed to parse response JSON\n");
            return 1;
        }

        cJSON *choices = cJSON_GetObjectItem(json, "choices");
        if (!cJSON_IsArray(choices) || cJSON_GetArraySize(choices) == 0) {
            fprintf(stderr, "no choices in response\n");
            cJSON_Delete(json);
            return 1;
        }

        cJSON *first = cJSON_GetArrayItem(choices, 0);
        cJSON *agent_response = cJSON_GetObjectItem(first, "message");
        cJSON *content = cJSON_GetObjectItem(agent_response, "content");
        cJSON *tool_calls = cJSON_GetObjectItem(agent_response, "tool_calls");

        cJSON_AddItemToArray(messages, cJSON_Duplicate(agent_response, true));

        if (cJSON_IsArray(tool_calls) && cJSON_GetArraySize(tool_calls) > 0) {
            int size = cJSON_GetArraySize(tool_calls);
            for (int i = 0; i < size; i++) {
                cJSON *tool_call = cJSON_GetArrayItem(tool_calls, i);
                cJSON *id = cJSON_GetObjectItem(tool_call, "id");
                cJSON *function = cJSON_GetObjectItem(tool_call, "function");
                cJSON *name = cJSON_GetObjectItem(function, "name");
                cJSON *arguments = cJSON_GetObjectItem(function, "arguments");
                char *name_str = cJSON_GetStringValue(name);
                cJSON *parsed_arguments = cJSON_Parse(cJSON_GetStringValue(arguments));
                if (!strcmp(name_str, "Read")) {
                    char *file_path =
                        cJSON_GetStringValue(cJSON_GetObjectItem(parsed_arguments, "file_path"));
                    char *contents = handleReadTool(file_path);
                    cJSON *tool_result = cJSON_CreateObject();
                    cJSON_AddStringToObject(tool_result, "role", "tool");
                    cJSON_AddStringToObject(tool_result, "tool_call_id", cJSON_GetStringValue(id));
                    cJSON_AddStringToObject(tool_result, "content", contents);
                    cJSON_AddItemToArray(messages, tool_result);
                    free(contents);
                } else if (!strcmp(name_str, "Write")) {
                    char *file_path =
                        cJSON_GetStringValue(cJSON_GetObjectItem(parsed_arguments, "file_path"));
                    char *contents =
                        cJSON_GetStringValue(cJSON_GetObjectItem(parsed_arguments, "content"));
                    handleWriteTool(file_path, contents);
                    cJSON *tool_result = cJSON_CreateObject();
                    cJSON_AddStringToObject(tool_result, "role", "tool");
                    cJSON_AddStringToObject(tool_result, "tool_call_id", cJSON_GetStringValue(id));
                    cJSON_AddStringToObject(tool_result, "content", contents);
                    cJSON_AddItemToArray(messages, tool_result);
                } else if (!strcmp(name_str, "Bash")) {
                    char *command =
                        cJSON_GetStringValue(cJSON_GetObjectItem(parsed_arguments, "command"));
                    char *contents = handleBashTool(command);
                    cJSON *tool_result = cJSON_CreateObject();
                    cJSON_AddStringToObject(tool_result, "role", "tool");
                    cJSON_AddStringToObject(tool_result, "tool_call_id", cJSON_GetStringValue(id));
                    cJSON_AddStringToObject(tool_result, "content", contents);
                    cJSON_AddItemToArray(messages, tool_result);
                    free(contents);
                } else {
                    fprintf(stderr, "Unknown tool: %s\n", name_str);
                    cJSON_free(parsed_arguments);
                    cJSON_free(json);
                    break;
                }
                cJSON_free(parsed_arguments);
            }
        } else {
            printf("%s", cJSON_GetStringValue(content));
            cJSON_Delete(json);
            break;
        }

        cJSON_Delete(json);
    }

    cJSON_Delete(messages);
    cJSON_Delete(tools);
    return 0;
}
