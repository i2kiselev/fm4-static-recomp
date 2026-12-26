# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import json
import os
from pathlib import Path
import re
from urllib.request import Request, urlopen


EXECUTE = r'\b(?:iex|invoke-expression)\b'
DOWNLOAD = r'\b(?:irm|iwr|invoke-restmethod|invoke-webrequest)\b'
SOURCE = r"""(?:-usebasicparsing\s+)?(?:-uri\s+)?(?:https?://|["'($]|\w[\w-]*\.)"""
REMOTE_COMMAND = re.compile(
    rf'{EXECUTE}\s*(?:-command\s+)?\((?:'
    rf'\s*{DOWNLOAD}\s+{SOURCE}|'
    r'[^;\r\n|]*\.DownloadString\s*\()'
    rf'|{DOWNLOAD}\s+{SOURCE}[^;\r\n|]*\|\s*{EXECUTE}',
    re.IGNORECASE)


def action_for(body):
    text = re.sub(r'[\u200b-\u200d\ufeff]', '', body)
    plain = text.replace('`', '')
    if REMOTE_COMMAND.search(text) or REMOTE_COMMAND.search(plain):
        return 'delete'
    if re.search(EXECUTE, text, re.IGNORECASE) or re.search(EXECUTE, plain, re.IGNORECASE):
        return 'hide'
    return None


def graphql(query, subject):
    request = Request('https://api.github.com/graphql',
                      data=json.dumps({'query': query, 'variables': {'id': subject}}).encode(),
                      headers={'Authorization': 'Bearer ' + os.environ['GITHUB_TOKEN'],
                               'Content-Type': 'application/json'})
    with urlopen(request, timeout=15) as response:
        result = json.load(response)
    if result.get('errors'):
        if result.get('data') == {'node': None} and all(
                error.get('type') == 'NOT_FOUND' for error in result['errors']):
            return result['data']
        raise RuntimeError('GitHub GraphQL error: ' + result['errors'][0].get('type', 'unknown'))
    return result['data']


def moderate(comment, issue_number):
    if not action_for(comment['body']):
        return
    subject = comment['node_id']
    current = graphql('''
        query($id: ID!) {
          node(id: $id) { ... on IssueComment { body isMinimized } }
        }
    ''', subject)['node']
    if not current:
        return
    action = action_for(current['body'])
    if action == 'delete':
        result = graphql('''
            mutation($id: ID!) {
              deleteIssueComment(input: {id: $id, clientMutationId: "delete"}) { clientMutationId }
            }
        ''', subject)
        if result['deleteIssueComment'] != {'clientMutationId': 'delete'}:
            raise RuntimeError('GitHub did not confirm comment deletion')
        outcome = 'Deleted'
    elif action == 'hide' and not current['isMinimized']:
        result = graphql('''
            mutation($id: ID!) {
              minimizeComment(input: {subjectId: $id, classifier: SPAM}) {
                minimizedComment { isMinimized }
              }
            }
        ''', subject)
        if not result['minimizeComment']['minimizedComment']['isMinimized']:
            raise RuntimeError('GitHub did not hide the comment')
        outcome = 'Hid'
    else:
        return
    print(f"{outcome} issue #{issue_number} comment {comment['id']} by @{comment['user']['login']}")


if __name__ == '__main__':
    event = json.loads(Path(os.environ['GITHUB_EVENT_PATH']).read_bytes())
    moderate(event['comment'], event['issue']['number'])
